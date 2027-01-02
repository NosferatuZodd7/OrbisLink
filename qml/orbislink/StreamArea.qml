// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The window's central area: the Remote Play video, and what can be done
// before there is any (register the PC on the console, wake it, connect).
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic
import QtQuick.Layouts

Item {
    id: root

    // The console accepted a registration made from here.
    signal registeredHere()

    // Here and not in the card: choosing a console rebuilds the list of
    // cards, and a handler whose card has just been destroyed stops halfway,
    // so the connection would only start on a second click.
    function chooseAndConnect(address) {
        if (root.useConsole(address))
            root.connectConsole()
    }
    // Every connection starts here, with the account shown on the card; with
    // two or more saved accounts and none chosen for this console, which one
    // is asked first. The session then uses that account's own registration
    // and PIN (never another account's).
    function connectConsole() {
        if (stream.streaming || stream.sessionState === "connecting" || stream.connectStage.length > 0)
            return
        var accounts = app.accounts
        // The account on the card goes in; the question comes only when the
        // console has none of the saved ones yet.
        var chosen = false
        for (var i = 0; i < accounts.length; ++i)
            if (accounts[i].accountId === stream.savedAccountId)
                chosen = true
        if (accounts.length >= 2 && !chosen) {
            accountPicker.ask()
            return
        }
        if (accounts.length >= 1 && !chosen)
            stream.useAccount(accounts[0].accountId)
        stream.connectOneClick()
    }
    // Whether a saved console answers on FTP: for the one in use, what the
    // service check says; for the others, the last probeFtp.
    function ftpOk(entry) {
        return entry.active ? app.ftpState === "available"
                            : app.ftpReachable[entry.address] === true
    }

    readonly property var consoleInUse: app.consoles.find(one => one.active)
    readonly property string addressInUse: consoleInUse ? consoleInUse.address : ""
    readonly property string idInUse: consoleInUse ? consoleInUse.id : ""
    // What makes a card's console the one in use. What is under way goes on, on its own console.
    // Not the second half of a double click: the cards have changed places, and it finds another one under the mouse.
    function useConsole(address) {
        if (address === root.addressInUse)
            return true
        if (justUsed.running)
            return false
        justUsed.start()
        app.selectConsole(address)
        return true
    }
    Timer {
        id: justUsed
        interval: Qt.styleHints.mouseDoubleClickInterval
    }

    // Forget, with Undo: the card goes at once, the console leaves the list
    // when the notice does (5 s), unless Undo was pressed.
    // shortcut: a forget still pending when the app quits (under a window, say) is not done: the console stays.
    property string forgetting: "" // its id: another console may have its address by then
    property string forgetText: ""
    function forget(address, name) {
        var before = commitForget(true) // why the one forgotten just before stays, if it does: said with this one's
        if (keepsForget(address))
            return
        forgetting = app.consoles.find(one => one.address === address).id
        forgetText = (before ? before + " " : "") + qsTr("%1 was forgotten.").arg(name)
        toast.actionText = qsTr("Undo")
        toast.show(forgetText, "info")
    }
    function keepsForget(address) {
        var why = app.staysInList(address)
        if (why.length > 0)
            toast.show(why, "warn")
        return why.length > 0
    }
    // Not under an open window or menu, which may be about that console: once it closes.
    function commitForget(atOnce) {
        if (forgetting.length === 0 || (atOnce !== true && app.windowOpen()))
            return ""
        var its = app.consoles.find(one => one.id === forgetting)
        forgetting = ""
        toast.actionText = ""
        var why = its ? app.staysInList(its.address) : ""
        if (why.length > 0)
            toast.show(why, "warn")
        else if (its)
            app.removeConsole(its.address)
        return why
    }
    // Nothing tells that a menu closed.
    Timer {
        interval: 100
        repeat: true
        running: root.forgetting.length > 0 && !toast.shown
        onTriggered: root.commitForget()
    }
    // Chosen before the notice goes, from the console chip say: it stays.
    onIdInUseChanged: {
        if (forgetting.length === 0 || forgetting !== idInUse)
            return
        forgetting = ""
        if (toast.text === forgetText) {
            toast.actionText = ""
            toast.hide()
        }
    }
    Connections {
        target: toast
        function onAction() {
            if (root.forgetting.length > 0) {
                root.forgetting = ""
                toast.actionText = ""
            }
        }
        function onShownChanged() { if (!toast.shown) root.commitForget() }
        // Another notice took its place: the Undo goes with it, and the console once that one goes (it may have to say why not).
        function onTextChanged() { if (root.forgetting.length > 0 && toast.text !== root.forgetText) toast.actionText = "" }
    }

    // FTP only: the console becomes the one in use (if it was not) and the
    // file browser opens on it.
    function openFtp(address) {
        if (root.useConsole(address))
            app.openFiles()
    }

    // Where things go. Without a picture this is a page like the others: it
    // draws no panel of its own and keeps the sheet's margins. With one, the
    // picture sits in a softly rounded frame; in full screen ("free") all of
    // that goes away — there the picture rules.
    readonly property bool free: typeof window !== "undefined" && window
                                  && window.streamFullscreen

    Rectangle {
        id: videoStage
        anchors.fill: parent
        anchors.leftMargin: root.free ? 0 : root.streaming ? Theme.space4 : Theme.space6
        anchors.rightMargin: root.free ? 0 : root.streaming ? Theme.space4 : Theme.space6
        anchors.topMargin: root.free ? 0 : root.streaming ? Theme.space4 : Theme.space6
        anchors.bottomMargin: root.free ? 0 : Theme.space3
        radius: root.free || !root.streaming ? 0 : Theme.radiusCard
        // The stage's dark whenever there is a picture; idle, the sheet shows through.
        color: root.streaming ? Theme.stageIdle : "transparent"
        border.width: root.streaming && !root.free ? Theme.hairline : 0
        border.color: Theme.hudEdge
        clip: true

        Behavior on anchors.leftMargin { NumberAnimation { duration: Theme.normal; easing.type: Easing.BezierSpline; easing.bezierCurve: Theme.ease } }
        Behavior on radius { NumberAnimation { duration: Theme.normal; easing.type: Easing.BezierSpline; easing.bezierCurve: Theme.ease } }
    }
    // The video cannot be clipped round: its square corners are covered by
    // the sheet's colour outside the stage's arc (painted once per theme).
    component StageCorner: Canvas {
        property int turn: 0
        width: videoStage.radius
        height: videoStage.radius
        z: 2
        visible: root.streaming && !root.free && width > 0
        rotation: turn * 90
        readonly property color sheet: Theme.over(Theme.withAlpha(Theme.surfaceContent, Theme.surfaceContentOpacity),
                                                  Theme.backdropBase)
        onSheetChanged: requestPaint()
        onWidthChanged: requestPaint()
        onVisibleChanged: if (visible) requestPaint()
        onPaint: {
            var ctx = getContext("2d")
            ctx.reset()
            var r = width
            ctx.fillStyle = sheet
            ctx.beginPath()
            ctx.moveTo(0, 0)
            ctx.lineTo(r, 0)
            ctx.arc(r, r, r, -Math.PI / 2, Math.PI, true)
            ctx.closePath()
            ctx.fill()
            // The stage's edge, over it.
            ctx.strokeStyle = Theme.hudEdge
            ctx.lineWidth = Theme.hairline
            ctx.beginPath()
            ctx.arc(r, r, Math.max(0, r - Theme.hairline / 2), Math.PI, -Math.PI / 2)
            ctx.stroke()
        }
    }
    StageCorner { x: videoStage.x; y: videoStage.y; turn: 0 }
    StageCorner { x: videoStage.x + videoStage.width - width; y: videoStage.y; turn: 1 }
    StageCorner { x: videoStage.x + videoStage.width - width; y: videoStage.y + videoStage.height - height; turn: 2 }
    StageCorner { x: videoStage.x; y: videoStage.y + videoStage.height - height; turn: 3 }

    // Tests the object itself and not just the flag: when closing the window
    // the controller dies before the bindings, and without this the log fills
    // up with "Cannot read property of null".
    readonly property bool built: typeof stream !== "undefined" && stream !== null
    // A rate in bytes per second, in KB/s or MB/s; "—" when not known.
    function rate(bytes) {
        if (bytes < 0)
            return "—"
        if (bytes < 1024 * 1024)
            return qsTr("%1 KB/s").arg((bytes / 1024).toFixed(bytes < 10 * 1024 ? 1 : 0))
        return qsTr("%1 MB/s").arg((bytes / (1024 * 1024)).toFixed(1))
    }
    // The two sessions: Remote Play's first one (stream) and a second one at
    // once on another console (stream2). Starting again with another picture
    // counts as live: the stage, its bar and the full screen stay through the
    // console's pause.
    readonly property bool has2: typeof stream2 !== "undefined" && stream2 !== null
    readonly property bool live1: built && window.live1
    readonly property bool live2: has2 && window.live2
    readonly property bool streaming: live1 || live2
    readonly property bool both: live1 && live2
    // The session the bar acts on and the keyboard goes to: the one picked
    // on screen with two, else the one there is.
    readonly property var cur: !built ? null
        : both ? (window.focusedSession === 2 ? stream2 : stream)
        : live2 ? stream2 : stream
    readonly property string consoleState: built ? stream.consoleState : "unknown"
    readonly property bool registered: built && stream.registered
    readonly property string sessionState: built ? stream.sessionState : "idle"

    // ───────────────────────────── video
    //
    // Each picture's place on the stage: the whole of it with one session;
    // with two, side by side, one over the other, or the second small in a
    // corner over the first (app.streamLayout).
    readonly property real stageX: videoStage.x + 1
    readonly property real stageY: videoStage.y + 1
    readonly property real stageW: videoStage.width - 2
    readonly property real stageH: videoStage.height - 2
    readonly property string layout: app.streamLayout
    readonly property real gap: Theme.space1
    readonly property rect rect1: {
        if (!both)
            return Qt.rect(stageX, stageY, stageW, stageH)
        if (layout === "stacked")
            return Qt.rect(stageX, stageY, stageW, (stageH - gap) / 2)
        if (layout === "pip")
            return Qt.rect(stageX, stageY, stageW, stageH)
        return Qt.rect(stageX, stageY, (stageW - gap) / 2, stageH)
    }
    readonly property rect rect2: {
        if (!both)
            return Qt.rect(stageX, stageY, stageW, stageH)
        if (layout === "stacked")
            return Qt.rect(stageX, stageY + (stageH + gap) / 2, stageW, (stageH - gap) / 2)
        if (layout === "pip") {
            var w = Math.max(220, stageW * 0.3)
            var h = w * 9 / 16
            return Qt.rect(stageX + stageW - w - Theme.space4, stageY + stageH - h - Theme.space4, w, h)
        }
        return Qt.rect(stageX + (stageW + gap) / 2, stageY, (stageW - gap) / 2, stageH)
    }

    // One picture: its box in its place (a centred 4:3 box for PS1/PS2 games),
    // the session's notes over it, and — with two — the ring of the one
    // played; a press anywhere on it picks it.
    //
    // The video is loaded apart because it is the only place with "import
    // QtMultimedia": where that module does not exist, this part fails on its
    // own and the rest of the window opens anyway.
    component Stage: Item {
        id: stage
        property var ctrl: null
        property int number: 1
        property bool live: false
        property rect place: Qt.rect(0, 0, 0, 0)
        readonly property bool picked: root.both && window.focusedSession === number
        readonly property alias loader: picture
        // Connecting: its Cancel is on the stage.
        readonly property bool asking: live && ctrl !== null && !ctrl.streaming && !ctrl.restarting
        x: place.x
        y: place.y
        width: place.width
        height: place.height
        visible: live
        // Over the first in a corner: a frame, a shadow of black around it.
        Rectangle {
            anchors.fill: parent
            color: Theme.stageIdle
            visible: root.both
            radius: root.layout === "pip" && stage.number === 2 ? Theme.radiusRow : 0
            // The small one stands out from the big one behind it.
            border.width: root.layout === "pip" && stage.number === 2 ? Theme.hairline : 0
            border.color: Theme.onStageMuted
        }
        Loader {
            id: picture
            readonly property bool boxed: app.streamAspect === "4:3"
            width: boxed ? Math.min(stage.width, stage.height * 4 / 3) : stage.width
            height: boxed ? Math.min(stage.height, stage.width * 3 / 4) : stage.height
            x: (stage.width - width) / 2
            y: (stage.height - height) / 2
            active: root.built && stage.ctrl !== null
            Component.onCompleted: if (stage.ctrl) setSource("qrc:/qml/StreamVideo.qml", { ctrl: stage.ctrl })
            onStatusChanged: {
                if (status === Loader.Error)
                    console.warn("No QtMultimedia: Remote Play has nowhere to draw.")
            }
        }
        // Connecting (a second session has no card for it): what it is doing,
        // and the way out, in the middle of what the bar leaves; in one line
        // where that is low.
        GridLayout {
            readonly property real room: parent.height - (stage.place.y + stage.place.height > root.barTop ? root.barRoom : 0)
            x: Math.round((parent.width - width) / 2)
            y: Math.round((room - height) / 2)
            visible: stage.asking
            columns: room < 3 * Theme.controlHeight + 4 * Theme.space3 ? 3 : 1
            columnSpacing: Theme.space3
            rowSpacing: Theme.space3
            Spinner {
                Layout.alignment: Qt.AlignCenter
                look: Theme.stageLook
            }
            Text {
                textFormat: Text.PlainText
                Layout.alignment: Qt.AlignCenter
                text: !stage.ctrl ? ""
                    : stage.ctrl.connectStage === "waking" ? qsTr("Waking %1…").arg(root.consoleNameOf(stage.ctrl.address))
                    : qsTr("Connecting to %1…").arg(root.consoleNameOf(stage.ctrl.address))
                color: Theme.onStage
                font: Theme.typeBodyStrong
            }
            StyledButton {
                Layout.alignment: Qt.AlignCenter
                look: Theme.stageLook
                text: qsTr("Cancel")
                onClicked: {
                    if (stage.ctrl.connectStage.length > 0)
                        stage.ctrl.cancelOneClick()
                    else
                        stage.ctrl.stopStream()
                }
            }
        }
        // Starting again with another picture: what is happening, on the
        // black. The last picture stays until its session has closed: it is
        // darkened, or a bright one would hide the text. Laid out as the note
        // above: its Cancel under the bar would end the other session.
        Rectangle {
            anchors.fill: parent
            visible: restartNote.visible
            color: Theme.stageScrimMid
            radius: root.layout === "pip" && stage.number === 2 ? Theme.radiusRow : 0
        }
        GridLayout {
            id: restartNote
            readonly property real room: parent.height - (stage.place.y + stage.place.height > root.barTop ? root.barRoom : 0)
            readonly property bool low: room < 3 * Theme.controlHeight + 4 * Theme.space3
            x: Math.round((parent.width - width) / 2)
            y: Math.round((room - height) / 2)
            width: Math.min(420, parent.width - 2 * Theme.space3)
            visible: stage.ctrl !== null && stage.ctrl.restarting
            columns: low ? 3 : 1
            columnSpacing: Theme.space2
            rowSpacing: Theme.space3
            Spinner {
                Layout.alignment: Qt.AlignCenter
                look: Theme.stageLook
            }
            Text {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                horizontalAlignment: restartNote.low ? Text.AlignLeft : Text.AlignHCenter
                wrapMode: Text.WordWrap
                text: stage.ctrl ? stage.ctrl.sessionDetail : ""
                color: Theme.onStage
                font: restartNote.low ? Theme.typeCaption : Theme.typeBodyStrong
            }
            StyledButton {
                Layout.alignment: Qt.AlignCenter
                visible: stage.ctrl !== null && stage.ctrl.returning
                look: Theme.stageLook
                chip: restartNote.low
                text: qsTr("Cancel")
                onClicked: stage.ctrl.stopStream()
                // Back in the game: the keys go to it again, and not to a
                // button that is no longer there.
                onVisibleChanged: if (!visible && activeFocus) Qt.callLater(root.focusPicture)
            }
        }
        // The console is showing something it does not stream (YouTube, a
        // film): the picture goes dark, and this says why instead of looking
        // frozen.
        Column {
            anchors.centerIn: parent
            width: Math.min(Theme.stateViewWidth, parent.width - 2 * Theme.space6)
            spacing: Theme.space2
            visible: stage.live && stage.ctrl !== null && stage.ctrl.cantDisplay
            Icon {
                anchors.horizontalCenter: parent.horizontalCenter
                name: "monitor"
                size: Theme.iconHero
                color: Theme.onStageMuted
            }
            Text {
                textFormat: Text.PlainText
                width: parent.width
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.WordWrap
                color: Theme.onStage
                font: Theme.typeBodyStrong
                text: qsTr("The console is not streaming this screen")
            }
            Text {
                textFormat: Text.PlainText
                width: parent.width
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.WordWrap
                color: Theme.onStageMuted
                font: Theme.typeBody
                lineHeightMode: Text.FixedHeight
                lineHeight: Theme.lineBody
                text: qsTr("Video apps such as YouTube or Netflix are not sent over Remote Play. "
                           + "Close the app or press the PS button for the home screen; the "
                           + "picture comes back by itself.")
            }
        }
        // With two: its console's name in a corner, and a ring on the one
        // played.
        Rectangle {
            // Not over the way out of the small one while it starts again.
            visible: root.both && !(restartNote.visible && root.layout === "pip" && stage.number === 2)
            // At the top: the bar takes the foot.
            anchors.left: parent.left
            anchors.top: parent.top
            anchors.margins: Theme.space3
            width: Math.ceil(nameTag.implicitWidth) + 2 * Theme.space3
            height: Theme.tagHeight
            radius: Theme.corner(height)
            color: Theme.hudFill
            border.width: Theme.hairline
            border.color: stage.picked ? Theme.stageLook.focusRing : Theme.hudEdge
            Text {
                id: nameTag
                textFormat: Text.PlainText
                anchors.centerIn: parent
                text: root.consoleNameOf(stage.ctrl ? stage.ctrl.address : "")
                      + (stage.picked ? "  ·  " + qsTr("played") : "")
                color: Theme.onStage
                font: Theme.typeCaption
            }
        }
        Rectangle {
            anchors.fill: parent
            color: "transparent"
            visible: stage.picked
            border.width: Theme.focusWidth
            border.color: Theme.stageLook.focusRing
            radius: root.layout === "pip" && stage.number === 2 ? Theme.radiusRow : 0
        }
        // A press picks it, without taking the press from the picture (the
        // mouse can be the touchpad): on a layer over it, which only watches
        // (a passive grab) and lets the press go on to the picture.
        Item {
            anchors.fill: parent
            PointHandler {
                id: picker
                acceptedButtons: Qt.AllButtons
                onActiveChanged: {
                    if (!active || !root.both)
                        return
                    // Under the small one in a corner, the big one does not
                    // take the press: the small one is what was pressed.
                    if (stage.number === 1 && root.layout === "pip") {
                        var p = stage2.mapFromItem(stage, picker.point.position.x, picker.point.position.y)
                        if (stage2.contains(p))
                            return
                    }
                    window.focusedSession = stage.number
                }
            }
        }
    }

    // The consoles a second session can go to: registered on this PC (a
    // registration of theirs is known), saved in the list, and not the one
    // already streaming.
    readonly property var secondCandidates: {
        if (!built || !has2)
            return []
        // Re-read when the registrations change (canConnectTo reads them).
        var regs = stream.registrations
        var held = [stream.sessionAddress, stream2.sessionAddress]
        var out = []
        for (var i = 0; i < app.consoles.length; ++i) {
            var c = app.consoles[i]
            if (held.indexOf(c.address) >= 0)
                continue
            // The same rule connecting will use: a registration of this PC
            // there, for its account or another.
            if (regs !== undefined && stream2.canConnectTo(c.address))
                out.push(c)
        }
        return out
    }
    function startSecond(address) {
        // Whichever controller is free: the second while the first streams,
        // the first once it has ended and the second goes on.
        if (!live1)
            stream.connectTo(address)
        else
            stream2.connectTo(address)
    }
    // A menu of the bar over the picture: above its button, inside the stage.
    component BarMenu: StyledMenu {
        above: true
        gap: Theme.space2
        x: Math.min(0, videoStage.mapToItem(null, videoStage.width, 0).x - Theme.space3 - width - anchor.x)
    }
    BarMenu {
        id: secondMenu
        Instantiator {
            model: root.secondCandidates
            delegate: StyledMenuItem {
                required property var modelData
                text: modelData.name + (modelData.type === "ps5" ? "  ·  PS5" : modelData.type === "ps4" ? "  ·  PS4" : "")
                iconName: modelData.type === "ps5" ? "monitor" : "gamepad"
                onTriggered: root.startSecond(modelData.address)
            }
            onObjectAdded: (index, object) => secondMenu.insertItem(index, object)
            onObjectRemoved: (index, object) => secondMenu.removeItem(object)
        }
    }
    BarMenu {
        id: layoutMenu
        Repeater {
            model: [["side", "columns", qsTr("Side by side")], ["stacked", "rows", qsTr("One over the other")],
                    ["pip", "picture-in-picture", qsTr("One small over the other")]]
            delegate: StyledMenuItem {
                required property var modelData
                text: modelData[2]
                iconName: app.streamLayout === modelData[0] ? "check" : modelData[1]
                onTriggered: app.streamLayout = modelData[0]
            }
        }
        MenuSeparator {
            contentItem: Rectangle { implicitHeight: Theme.hairline; color: Theme.divider }
        }
        // The controller, the keyboard and the sound to the other picture
        // (a click on it does the same).
        StyledMenuItem {
            text: qsTr("Play the other one")
            iconName: "gamepad"
            onTriggered: window.focusedSession = window.focusedSession === 1 ? 2 : 1
        }
    }

    function consoleNameOf(address) {
        for (var i = 0; i < app.consoles.length; ++i)
            if (app.consoles[i].address === address)
                return app.consoles[i].name
        return address
    }

    Stage {
        id: stage1
        z: 1
        ctrl: root.built ? stream : null
        number: 1
        live: root.live1
        place: root.rect1
    }
    Stage {
        id: stage2
        // Over the first, in a corner, in picture in picture.
        z: 1
        ctrl: root.has2 ? stream2 : null
        number: 2
        live: root.live2
        place: root.rect2
    }
    // A picture plays with nothing on it to click but the bar.
    readonly property bool playing: streaming && !stage1.asking && !stage2.asking
    // What the bar takes at the picture's foot, and where that starts.
    readonly property real barRoom: Theme.space4 + streamToolbar.height
    readonly property real barTop: videoStage.y + videoStage.height - barRoom
    // The first picture's box (the bar and the help sit relative to it).
    readonly property Item videoLoader: stage1.loader

    readonly property bool videoReady: stage1.loader.status === Loader.Ready
    // The keyboard to the picture played (a page over it was closed, or
    // another picture was picked).
    function focusPicture() {
        var stage = cur === stream2 ? stage2 : stage1
        if (streaming && stage.loader.status === Loader.Ready)
            stage.loader.item.forceActiveFocus()
    }
    readonly property var curStream: cur
    onCurStreamChanged: Qt.callLater(focusPicture)

    onStreamingChanged: {
        if (streaming) {
            launching = false
            Qt.callLater(focusPicture)
            if (built && stream.fullscreenOnConnect)
                window.setStreamFullscreen(true)
        } else {
            if (built)
                stream.releaseAllKeys()
            window.setStreamFullscreen(false)
        }
    }

    // ───────────────────────────── the consoles, when there is no picture
    //
    // The app's dashboard: the page's head (what is true right now — how
    // many consoles, the one in use with its jailbreak and firmware, once
    // they said them, and what the queue is doing — and Add console), then
    // the console in use as one wide card, the others three across under
    // it with Add console, all of a row one height. What the console in use
    // calls for (the registration PIN, the reason for a failure, the game
    // running) is said in its card. With no console, the page is one way
    // in: the logo, Add console and preparing the console.
    //
    // The console in use first, then the others in their order.
    readonly property var ordered: {
        var first = [], rest = []
        for (var i = 0; i < app.consoles.length; ++i)
            (app.consoles[i].active && first.length === 0 ? first : rest).push(app.consoles[i])
        return first.concat(rest)
    }
    // The card of the console in use (the launch view acts through it).
    property Item activeCard: null
    // The launch view ("Change ›" on the card in use), until Esc, the way
    // back, or the session it starts.
    property bool launching: false
    onActiveCardChanged: if (!activeCard) launching = false
    readonly property string inUse: ordered.length > 0 && ordered[0].active ? ordered[0].address : ""
    onInUseChanged: launching = false

    // What the page says about the console in use, in its card.
    readonly property bool noteOffline: built && !(sessionState === "failed" && stream.sessionDetail.length > 0)
                                        && consoleState === "offline"
                                        && !(stream.directReachable && app.ftpState === "available")
    readonly property string note: {
        if (!built)
            return ""
        if (sessionState === "failed" && stream.sessionDetail.length > 0)
            return stream.sessionDetail
        if (consoleState === "offline" && stream.directReachable && app.ftpState === "available")
            return qsTr("This console does not answer the network search, but takes a direct "
                        + "connection: Remote Play connects all the same.")
        if (consoleState === "offline")
            return qsTr("Check the IP in the settings, and that the console is on the "
                        + "same network.")
        if (!registered && consoleState !== "unknown")
            return stream.consolePs5
                ? qsTr("On the PS5: Settings → System → Remote Play → Link Device. An "
                       + "8-digit PIN appears.")
                : qsTr("On the console: Settings → Remote Play Connection Settings → Add "
                       + "Device. An 8-digit PIN appears.")
        if (stream.runningApp.length > 0)
            return qsTr("Running: %1").arg(stream.runningApp)
        return ""
    }

    // The theme's scene (a fire, a flower), with a column of its own at the
    // right of the cards when the page is wide and tall enough for both; else
    // the cards have it all. It stands on the page's foot and reaches the
    // pane's edge; what it throws to the left passes behind the cards.
    readonly property real sceneColumn: Theme.scene.length > 0 && app.scene.shown && app.consoles.length > 0
                                        && videoStage.width >= 800 && videoStage.height >= 460
                                        ? Math.round(videoStage.width * 0.36) : 0
    SceneSlot {
        // At rest while another page is over this one.
        visible: cardScroll.visible && root.sceneColumn > 0 && window.overSection.length === 0
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        anchors.margins: Theme.hairline
        width: root.sceneColumn + Theme.space6
        height: Math.round(videoStage.height - overview.height + Theme.space3)
    }

    Flickable {
        id: cardScroll
        anchors.fill: videoStage
        // The view reaches into the page's margin by the width of the cards'
        // focus and spotlight rings, so the column (header and cards) keeps
        // the page's edges and the rings are not clipped.
        anchors.leftMargin: -Theme.space2
        anchors.rightMargin: -Theme.space2
        visible: !root.streaming && !(root.launching && root.activeCard)
        clip: true
        contentWidth: width
        contentHeight: homeColumn.height + Theme.space3
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: ThemedScrollBar { policy: ScrollBar.AsNeeded }

        Column {
            id: homeColumn
            x: Theme.space2
            width: cardScroll.width - 2 * Theme.space2
            spacing: Theme.space6

            PageHeader {
                id: overview
                width: parent.width

                readonly property string jailbreak: app.jailbreaks[app.consoleAddress] || ""
                readonly property string henVersion: app.henVersions[app.consoleAddress] || ""
                readonly property var facts: {
                    if (app.consoles.length === 0)
                        return [qsTr("No consoles yet")]
                    var list = [qsTr("%n console(s)", "", app.consoles.length)]
                    if (app.consoleName.length > 0)
                        list.push(qsTr("%1 in use").arg(app.consoleName))
                    if (jailbreak.length > 0)
                        list.push(henVersion.length > 0 ? jailbreak + " " + henVersion : jailbreak)
                    if (app.consoleFirmware.length > 0)
                        list.push(qsTr("firmware %1").arg(app.consoleFirmware))
                    return list
                }

                title: qsTr("Your consoles")
                page: "consoles"
                subtitle: facts.join("  ·  ")

                // What the queue is doing, when it has something: the jobs
                // under way or waiting (Main's transfers pane counts them).
                Item {
                    readonly property int active: typeof transferPanel !== "undefined" ? transferPanel.activeCount : 0
                    visible: active > 0
                    width: queueTag.width
                    // As tall as the button beside it, the tag at its middle.
                    height: Theme.controlHeight
                    Tag {
                        id: queueTag
                        anchors.verticalCenter: parent.verticalCenter
                        tone: "accent"
                        // A speed is in it: "KB/s" stays as it is written.
                        asIs: true
                        iconName: "package"
                        text: qsTr("%n in the queue", "", parent.active)
                              + (app.queue.totalSpeedText.length > 0 ? "  ·  " + app.queue.totalSpeedText : "")
                    }
                }
                StyledButton {
                    visible: app.consoles.length > 0
                    iconName: "plus"
                    text: qsTr("Add console")
                    onClicked: addConsoleDialog.open()
                }
            }

            // No console yet: one way in, on a card of the page's width.
            Plate {
                id: firstConsole
                visible: app.consoles.length === 0
                level: "raised"
                width: parent.width
                height: Math.max(Math.ceil(firstState.implicitHeight) + 2 * Theme.space10,
                                 cardScroll.height - overview.height - homeColumn.spacing - Theme.space3)
                StateView {
                    id: firstState
                    anchors.centerIn: parent
                    width: Math.min(parent.width - 2 * Theme.cardPadding, Theme.stateViewWidth + Theme.space12)
                    title: qsTr("Add your first console")
                    text: qsTr("A PS4 or a PS5 on this network. It is found by itself, or you type its address.")
                    StyledButton {
                        primary: true
                        large: true
                        iconName: "plus"
                        text: qsTr("Add console")
                        onClicked: addConsoleDialog.open()
                    }
                    StyledButton {
                        subtle: true
                        large: true
                        iconName: "sparkles"
                        text: qsTr("Prepare the console")
                        onClicked: prepareDialog.begin()
                    }
                }
            }

            // The console in use the whole width, then three to a row (fewer
            // when the page is narrow); every card of a row as tall as the
            // one that needs most room, so their tops, feet and buttons line up.
            Flow {
                id: consoleGrid
                visible: app.consoles.length > 0
                readonly property int minCell: 250
                readonly property int cols: Math.max(1, Math.min(3, Math.floor((width + spacing) / (minCell + spacing))))
                readonly property int cell: Math.floor((width - spacing * (cols - 1)) / cols)
                readonly property int cellHeight: {
                    var tallest = 240
                    for (var i = 0; i < children.length; ++i) {
                        var needed = children[i].neededHeight
                        if (needed !== undefined && !children[i].wide && needed > tallest)
                            tallest = needed
                    }
                    return tallest
                }
                width: parent.width - (root.sceneColumn > 0 ? root.sceneColumn + Theme.space6 : 0)
                spacing: Theme.cardGap

                Repeater {
                    id: cardRepeater
                    // Counted, not listed: a new list would delete the card whose click
                    // is still running ("Use this console"), and close the app.
                    model: root.ordered.length
                    onItemAdded: (index, item) => { if (item.current) root.activeCard = item }
                    onItemRemoved: (index, item) => { if (item === root.activeCard) root.activeCard = null }

                    ConsoleCard {
                        id: consoleCard
                        required property int index
                        // Nothing for a moment, when there is one console less.
                        readonly property var modelData: root.ordered[index]
                            || ({ name: "", address: "", type: "", startMode: "", active: false })
                        objectName: "consoleCard"
                        onCurrentChanged: {
                            if (current)
                                root.activeCard = consoleCard
                            else if (root.activeCard === consoleCard)
                                root.activeCard = null
                        }
                        // Remote Play's own console: the one in use, except
                        // while a session holds another — what Remote Play says
                        // (state, name, stage) is that one's.
                        readonly property bool remote: root.built && modelData.address === stream.address
                        readonly property var other: root.built && !remote
                                                     ? stream.consoleStates[modelData.address] : undefined
                        wide: modelData.active
                        width: wide ? consoleGrid.width : consoleGrid.cell
                        height: wide ? neededHeight : consoleGrid.cellHeight
                        current: modelData.active
                        ftpAvailable: root.ftpOk(modelData)
                        jailbreak: app.jailbreaks[modelData.address] || ""
                        jailbreakNote: app.jailbreakNotes[modelData.address] || ""
                        startMode: modelData.startMode
                        available: root.built
                        address: modelData.address
                        name: remote && stream.consoleName.length > 0
                              ? stream.consoleName : modelData.name
                        status: remote ? root.consoleState
                              : (other ? other.state : "unknown")
                        registered: remote ? root.registered : (other ? other.registered : false)
                        // It took a direct connection without answering the search.
                        direct: remote ? stream.directReachable
                                                 : modelData.connectsDirectly === true
                        // What the console said just now, if it answered; otherwise,
                        // what was stored the last time it answered.
                        kind: {
                            var answered = remote
                                ? (root.consoleState === "ready" || root.consoleState === "standby")
                                : (other !== undefined && other.state !== "offline"
                                   && other.state !== "unknown")
                            if (!answered)
                                return modelData.type
                            var ps5 = remote ? stream.consolePs5 : other.ps5
                            return ps5 ? "ps5" : "ps4"
                        }
                        connecting: remote && root.sessionState === "connecting"
                        searching: remote && stream.searching
                        stage: remote ? stream.connectStage : ""
                        quality: root.built ? qsTr("%1p · %2 fps").arg(stream.requestedResolution).arg(stream.requestedFps) : ""
                        note: remote && modelData.active ? root.note : ""
                        noteAction: root.noteOffline ? qsTr("Open the settings") : ""
                        noteIcon: "settings"
                        onNoteActed: window.openSettings(2)
                        onLaunch: root.launching = true
                        onConnect: root.connectConsole()
                        onCancel: {
                            if (stream.connectStage.length > 0)
                                stream.cancelOneClick()
                            else
                                stream.stopStream()
                        }
                        onEdit: root.register(!registered)
                        accounts: app.accounts
                        account: root.built ? stream.savedAccountId : ""
                        registeredAccounts: root.built ? stream.registeredAccounts : []
                        // The choice is this console's from now on: the next
                        // connection goes in with it, without asking.
                        onChooseAccount: function (accountId) {
                            stream.useAccount(accountId)
                            app.rememberAccountId(modelData.address, accountId)
                        }
                        onManageAccounts: {
                            settingsDialog.loadValues()
                            settingsDialog.section = 1
                            settingsDialog.open()
                        }
                        // Another console: it becomes the console in use and connects
                        // right away, in the same click (see chooseAndConnect).
                        onChoose: root.chooseAndConnect(modelData.address)
                        onUse: root.useConsole(modelData.address)
                        onDetails: window.openSettings(0)
                        onPrepare: prepareDialog.begin()
                        visible: root.forgetting !== modelData.id
                        // Not counting one whose Undo is still offered: it goes too.
                        forgettable: app.consoles.length - (root.forgetting.length > 0 ? 1 : 0) > 1
                        onRemove: root.forget(modelData.address, name)
                        onOpenFtp: root.openFtp(modelData.address)
                        spotlight: root.spotlightAddress.length > 0
                                   && root.spotlightAddress === modelData.address
                    }
                }

                AddConsoleCard {
                    width: consoleGrid.cell
                    height: consoleGrid.cellHeight
                    onAdd: addConsoleDialog.open()
                }
            }

            // OrbisLink TV, under the cards: only once a console is saved
            // (never on the empty page), and off for good once dismissed.
            SiblingTipCard {
                id: siblingTip
                visible: app.showSiblingTip && app.consoles.length > 0
                x: consoleGrid.x
                width: consoleGrid.width
            }
        }
    }
    // More below: the cards fade out at the foot instead of being cut.
    Rectangle {
        anchors.left: videoStage.left
        anchors.right: videoStage.right
        anchors.bottom: cardScroll.bottom
        height: Theme.space8
        visible: cardScroll.visible && cardScroll.contentHeight > cardScroll.height
                 && cardScroll.contentY < cardScroll.contentHeight - cardScroll.height - 1
        gradient: Gradient {
            GradientStop { position: 0.0; color: Theme.withAlpha(Theme.surfaceContent, 0) }
            GradientStop { position: 1.0; color: Theme.withAlpha(Theme.surfaceContent, Theme.surfaceContentOpacity) }
        }
    }

    // Remote Play's launch view, over the page's own margins.
    LaunchView {
        id: launchView
        anchors.fill: videoStage
        visible: !root.streaming && root.launching && root.activeCard !== null
        card: root.activeCard
        built: root.built
        onBack: root.launching = false
        onMoreSettings: window.openSettings(3)
    }

    // Screenshot only (--demo-sibling-tip card|details): the banner about
    // OrbisLink TV scrolled into view, or its details open.
    Timer {
        running: typeof demoSiblingTip !== "undefined" && demoSiblingTip.length > 0 && siblingTip.visible
        interval: 1500
        onTriggered: {
            cardScroll.contentY = Math.max(0, cardScroll.contentHeight - cardScroll.height)
            if (demoSiblingTip === "details")
                siblingTip.openDetails()
        }
    }

    // ───────────────────────────── bar during the stream
    //
    // A pill of the stage's dark at the foot of the picture, only as wide as
    // what is on it and never wider than the stage, so the game stays the
    // thing on screen. Its buttons in groups, a hairline between them:
    // the session (quality, a second console, the layout of two), the view
    // (picture shape, stats, full screen), the input (controller and keys,
    // microphone, sound), the captures (screenshot, recording), the transfers,
    // and the end (rest mode, End the session last, in danger). Every toggle
    // says its state in words. When the stage is narrower than all of it,
    // the view's lesser buttons fold into "⋯", then the toggles keep their
    // icons, then End the session its icon (the words stay in the tooltips).
    // It fades in when the mouse moves and goes when it rests; in full screen
    // it comes back when the mouse nears the foot.
    Rectangle {
        id: streamToolbar
        objectName: "streamToolbar"
        // Over both pictures.
        z: 3
        anchors.bottom: videoStage.bottom
        anchors.bottomMargin: Theme.space4 + (shown ? 0 : -Theme.space2)
        Behavior on anchors.bottomMargin { NumberAnimation { duration: Theme.normal; easing.type: Easing.BezierSpline; easing.bezierCurve: Theme.ease } }
        anchors.horizontalCenter: videoStage.horizontalCenter

        // The room on the stage, and how much of the bar folds to fit it:
        // 0 all, 1 toggles as icons, 2 the view's lesser buttons in "⋯",
        // 3 End the session as its icon, 4 the controller, the captures and
        // the transfers in "⋯" too (beside the transfers in a small window).
        readonly property real room: videoStage.width - 2 * Theme.space4
        readonly property var groups: [[qualityButton, secondButton, layoutButton],
                                       [aspectButton, statsButton, fullButton, moreButton],
                                       [padButton, micButton, soundButton],
                                       [shotButton, recordButton],
                                       [transfersButton],
                                       [restButton, endButton]]
        function need(level) {
            var total = 0, shownGroups = 0
            for (var g = 0; g < groups.length; ++g) {
                var w = 0, n = 0
                for (var i = 0; i < groups[g].length; ++i) {
                    var b = groups[g][i]
                    var wanted = b === moreButton ? level >= 2 && moreButton.wanted : b.wanted && level < b.foldAt
                    if (!wanted)
                        continue
                    w += level >= b.wordsOffAt ? b.iconWidth : b.fullWidth
                    ++n
                }
                if (n > 0) {
                    total += w + (n - 1) * hudRow.spacing
                    ++shownGroups
                }
            }
            return total + (shownGroups - 1) * (2 * hudRow.spacing + Theme.hairline) + 2 * Theme.space1
        }
        readonly property int level: need(0) <= room ? 0 : need(1) <= room ? 1 : need(2) <= room ? 2 : need(3) <= room ? 3 : 4
        width: Math.min(room, Math.ceil(need(level)))
        height: Theme.controlHeight + 2 * Theme.space1 + 2 * Theme.hairline
        clip: true

        readonly property bool wanted: root.streaming
            && (toolbarHover.hovered
                || (window.streamFullscreen
                    ? streamBar.containsMouse && streamBar.mouseY > streamBar.height - 110
                    : streamBar.containsMouse || streamHover.hovered))
        property bool shown: false
        onWantedChanged: {
            if (wanted) {
                hideDelay.stop()
                shown = true
            } else if (!root.streaming) {
                hideDelay.stop()
                shown = false
            } else {
                hideDelay.restart()
            }
        }
        // A short grace, so the bar does not flicker when the mouse leaves
        // it for a moment.
        Timer {
            id: hideDelay
            interval: 800
            onTriggered: streamToolbar.shown = false
        }
        HoverHandler { id: toolbarHover }
        // Not under a page open over the picture.
        visible: opacity > 0.01 && window.overSection.length === 0
        opacity: shown ? 1.0 : 0.0
        Behavior on opacity { NumberAnimation { duration: Theme.normal; easing.type: Easing.BezierSpline; easing.bezierCurve: Theme.ease } }
        color: Theme.hudFill
        radius: Theme.corner(height)
        border.width: Theme.hairline
        border.color: Theme.hudEdge

        // What is really arriving (the picture's size and the counted fps,
        // not what was asked: the console may send less without saying),
        // and, when the picture is not from the console in use, whose it is.
        readonly property string elsewhere: {
            if (!root.built || (!root.both && root.cur.address === app.consoleAddress))
                return ""
            return root.consoleNameOf(root.cur.address)
        }
        readonly property string arriving: {
            if (!root.built || root.cur.frameWidth <= 0)
                return ""
            return qsTr("%1×%2").arg(root.cur.frameWidth).arg(root.cur.frameHeight)
                   + (root.cur.measuredFps > 0 ? qsTr(" · %1 fps").arg(root.cur.measuredFps) : "")
                   + "  (" + (root.cur.hardwareDecoder ? qsTr("graphics card") : qsTr("processor")) + ")"
        }

        component Divider: Rectangle {
            anchors.verticalCenter: parent ? parent.verticalCenter : undefined
            width: Theme.hairline
            height: Theme.space5
            color: Theme.hudEdge
        }

        Row {
            id: hudRow
            readonly property int barLevel: streamToolbar.level
            x: Theme.space1 + Theme.hairline
            anchors.verticalCenter: parent.verticalCenter
            spacing: Theme.space1

            // ── The session
            // The picture asked of the console: its height and fps. A click
            // picks others; the session starts again with them (the console
            // only takes them when connecting).
            HudButton {
                id: qualityButton
                on: true
                asIs: true
                text: root.built ? qsTr("%1p · %2").arg(root.cur.requestedResolution).arg(root.cur.requestedFps) : ""
                trailingIcon: "chevron-down"
                tip: (streamToolbar.elsewhere.length > 0 ? streamToolbar.elsewhere + "\n" : "")
                     + qsTr("The picture asked of the console. Click for another: the session starts again with it.")
                onClicked: qualityMenu.openFrom(qualityButton)

                BarMenu {
                    id: qualityMenu
                    background: Plate { implicitWidth: Theme.listRowWidth * 3 / 5; level: "overlay" }
                    // Changing both at once would end the session twice.
                    function pick(resolution, fps) {
                        app.setStreamQuality(resolution, fps)
                        root.cur.changeQuality(resolution, fps)
                    }
                    StyledMenuItem {
                        enabled: false
                        text: qsTr("Resolution")
                    }
                    Repeater {
                        model: [1080, 720, 540, 360]
                        delegate: StyledMenuItem {
                            required property int modelData
                            // 1080p: a PS5 or a PS4 Pro (a PS4 sends 720p; the
                            // search does not tell a Pro apart).
                            text: modelData + "p"
                                  + (modelData === 1080 && root.built && !root.cur.consolePs5 ? "  " + qsTr("(PS4 Pro)") : "")
                            iconName: root.built && root.cur.requestedResolution === modelData ? "check" : ""
                            onTriggered: qualityMenu.pick(modelData, root.cur.requestedFps)
                        }
                    }
                    MenuSeparator {
                        contentItem: Rectangle { implicitHeight: Theme.hairline; color: Theme.divider }
                    }
                    StyledMenuItem {
                        enabled: false
                        text: qsTr("Frames per second")
                    }
                    Repeater {
                        model: [60, 30]
                        delegate: StyledMenuItem {
                            required property int modelData
                            text: qsTr("%1 fps").arg(modelData)
                            iconName: root.built && root.cur.requestedFps === modelData ? "check" : ""
                            onTriggered: qualityMenu.pick(root.cur.requestedResolution, modelData)
                        }
                    }
                }
            }
            // A second session at once, on another registered console.
            HudButton {
                id: secondButton
                wanted: !root.both && root.secondCandidates.length > 0
                foldAt: 2
                iconName: "screen-share"
                tip: qsTr("Remote Play on a second console at the same time")
                onClicked: secondMenu.openFrom(secondButton)
            }
            // With two: how they share the stage.
            HudButton {
                id: layoutButton
                wanted: root.both
                foldAt: 2
                iconName: root.layout === "stacked" ? "rows" : root.layout === "pip" ? "picture-in-picture" : "columns"
                tip: qsTr("The two pictures: side by side, one over the other, or one small over the other")
                onClicked: layoutMenu.openFrom(layoutButton)
            }
            Divider {}

            // ── The view
            // The picture's shape: as sent (16:9), 4:3 for PS1/PS2 games, or
            // stretched to the window. Each click moves to the next.
            HudButton {
                id: aspectButton
                readonly property var modes: ["fit", "4:3", "fill"]
                function next() {
                    var i = modes.indexOf(app.streamAspect)
                    app.streamAspect = modes[(i + 1) % modes.length]
                }
                foldAt: 2
                iconName: "ratio"
                text: root.aspectWord
                tip: qsTr("Picture shape: 16:9 as the console sends it, 4:3 for PS1/PS2 games, or Fill to stretch it to the window. Click to change.")
                onClicked: next()
            }
            // The connection: what comes in and goes out and how quickly the
            // console answers (the icon's colour says how it is); a click
            // keeps it on screen.
            HudButton {
                id: statsButton
                property bool pinned: false
                readonly property double ping: root.built ? root.cur.netPing : -1
                readonly property string grade: root.built ? root.cur.netGrade : "unknown"
                on: pinned
                wordsOffAt: 1
                iconName: "chart"
                text: qsTr("Stats")
                tone: grade === "good" ? look.ok : grade === "fair" ? look.warn
                    : grade === "poor" ? look.error : Theme.onStage
                tip: !root.built ? "" : (streamToolbar.arriving.length > 0 ? streamToolbar.arriving + "\n" : "")
                     + qsTr("Download: %1").arg(root.rate(root.cur.netDownload))
                     + (root.cur.netVideo > 0 ? "  " + qsTr("(picture: %1)").arg(root.rate(root.cur.netVideo)) : "")
                     + "\n" + qsTr("Upload: %1").arg(root.rate(root.cur.netUpload))
                     + "\n" + qsTr("Ping: %1").arg(ping < 0 ? "—" : qsTr("%1 ms").arg(ping < 10 ? ping.toFixed(1) : Math.round(ping)))
                     + "\n" + (root.cur.netInterface.length > 0
                                ? qsTr("This PC's connection (%1), everything it carries.").arg(root.cur.netInterface)
                                : qsTr("This PC's connection."))
                ToolTip.visible: (hovered || pinned) && streamToolbar.shown && tip.length > 0
                ToolTip.delay: pinned ? 0 : Theme.tooltipDelay
                onClicked: pinned = !pinned
            }
            HudButton {
                id: fullButton
                foldAt: 2
                iconName: window.streamFullscreen ? "minimize" : "maximize"
                tip: window.streamFullscreen ? qsTr("Leave full screen") : qsTr("Full screen")
                onClicked: window.setStreamFullscreen(!window.streamFullscreen)
            }
            // Folded: picture shape, full screen, a second console, the layout.
            HudButton {
                id: moreButton
                visible: streamToolbar.level >= 2
                iconName: "more-horizontal"
                tip: qsTr("More")
                onClicked: viewMenu.openFrom(moreButton)

                BarMenu {
                    id: viewMenu
                    StyledMenuItem {
                        iconName: "ratio"
                        text: qsTr("Picture shape: %1").arg(root.aspectWord)
                        onTriggered: aspectButton.next()
                    }
                    StyledMenuItem {
                        iconName: window.streamFullscreen ? "minimize" : "maximize"
                        text: window.streamFullscreen ? qsTr("Leave full screen") : qsTr("Full screen")
                        onTriggered: window.setStreamFullscreen(!window.streamFullscreen)
                    }
                    StyledMenuItem {
                        visible: secondButton.wanted
                        height: visible ? implicitHeight : 0
                        iconName: "screen-share"
                        text: qsTr("Remote Play on a second console…")
                        onTriggered: secondMenu.openFrom(moreButton)
                    }
                    StyledMenuItem {
                        visible: layoutButton.wanted
                        height: visible ? implicitHeight : 0
                        iconName: layoutButton.iconName
                        text: qsTr("The two pictures…")
                        onTriggered: layoutMenu.openFrom(moreButton)
                    }
                    StyledMenuItem {
                        visible: streamToolbar.level >= padButton.foldAt
                        height: visible ? implicitHeight : 0
                        iconName: padButton.iconName
                        text: qsTr("Keyboard map")
                        onTriggered: padButton.clicked()
                    }
                    StyledMenuItem {
                        visible: streamToolbar.level >= shotButton.foldAt
                        height: visible ? implicitHeight : 0
                        iconName: shotButton.iconName
                        text: qsTr("Screenshot (F12)")
                        onTriggered: shotButton.clicked()
                    }
                    StyledMenuItem {
                        visible: streamToolbar.level >= recordButton.foldAt
                        height: visible ? implicitHeight : 0
                        iconName: "circle-dot"
                        text: qsTr("Record (F10)")
                        onTriggered: recordButton.clicked()
                    }
                    StyledMenuItem {
                        visible: streamToolbar.level >= transfersButton.foldAt
                        height: visible ? implicitHeight : 0
                        iconName: transfersButton.iconName
                        text: qsTr("Transfers (F9)")
                        onTriggered: transfersButton.clicked()
                    }
                }
            }
            Divider {}

            // ── The input
            // The controller (green when one is connected), and the keyboard
            // map behind it.
            HudButton {
                id: padButton
                foldAt: 4
                iconName: "gamepad"
                tone: root.built && root.cur.gamepadName.length > 0 ? look.ok : Theme.onStage
                tip: root.built && root.cur.gamepadName.length > 0
                     ? qsTr("Controller: %1. Click for the keyboard map.").arg(root.cur.gamepadName)
                     : qsTr("No controller connected. Click for the keyboard map.")
                onClicked: keysDialog.open()
            }
            // The microphone must be visible: while it captures, the button
            // stays lit, so nobody can be heard without noticing.
            HudButton {
                id: micButton
                readonly property string micStatus: root.built ? root.cur.microphoneState : "off"
                wordsOffAt: 1
                lit: micStatus === "talking"
                iconName: micStatus === "talking" ? "mic" : "mic-off"
                text: micStatus === "talking" ? qsTr("Mic: on") : micStatus === "muted" ? qsTr("Mic: muted") : qsTr("Mic: off")
                tip: micStatus === "off"
                    ? qsTr("Send your microphone to the console")
                    : qsTr("Capturing from %1. Click to mute, or right-click to turn it off.").arg(root.cur.microphoneDevice)
                onClicked: {
                    if (micStatus === "off")
                        root.cur.setMicrophoneEnabled(true)
                    else
                        root.cur.setMicrophoneMuted(micStatus === "talking")
                }
                // Right click turns it off entirely, instead of just muting.
                onRightClicked: root.cur.setMicrophoneEnabled(false)
            }
            // Sound: its state, and a click mutes it.
            HudButton {
                id: soundButton
                readonly property string audioStatus: root.built ? root.cur.audioState : "stopped"
                readonly property bool broken: audioStatus === "error" || audioStatus === "no-device"
                wordsOffAt: 1
                on: root.built && !root.cur.muted && !broken
                iconName: broken || (root.built && root.cur.muted) ? "volume-off" : "volume"
                tone: broken ? look.error : Theme.onStage
                text: !root.built ? qsTr("Sound")
                     : broken ? qsTr("No sound")
                     : root.cur.muted ? qsTr("Sound: off")
                     : qsTr("Sound: on")
                tip: audioStatus === "no-device"
                        ? qsTr("This PC has no active sound output.")
                    : audioStatus === "error"
                        ? qsTr("The sound card refused the stream — see Ctrl+L.")
                    : audioStatus === "playing"
                        ? qsTr("Coming out of %1").arg(root.cur.audioDevice)
                        : qsTr("No sound has arrived from the console yet.")
                onClicked: root.cur.muted = !root.cur.muted
            }
            Divider { visible: shotButton.visible || recordButton.visible }

            // ── The captures
            // A screenshot of the picture played, at the stream's full size,
            // saved as PNG on this PC (F12).
            HudButton {
                id: shotButton
                foldAt: 4
                iconName: "camera"
                tip: root.built
                     ? qsTr("Screenshot (F12): saved as PNG in %1").arg(root.cur.capture.folder)
                     : ""
                onClicked: root.cur.capture.takeScreenshot()
                onRightClicked: root.cur.capture.openFolder()
            }
            // Recording (F10): the stream itself as it arrives, so the file has
            // exactly the stream's quality. While it records, a red dot and the
            // time; while it waits for the first full picture, a pulse.
            HudButton {
                id: recordButton
                readonly property bool recording: root.built && root.cur.capture.recording
                readonly property bool waiting: recording && root.cur.capture.recordingWaiting
                readonly property int seconds: recording ? root.cur.capture.recordingSeconds : 0
                // Recording, the time stays, or at least the lit button: it is what says so.
                wordsOffAt: recording ? 4 : 1
                foldAt: recording ? 99 : 4
                on: recording
                dot: true
                text: !recording ? qsTr("Record")
                    : qsTr("Recording %1").arg(Math.floor(seconds / 60) + ":" + ("0" + (seconds % 60)).slice(-2))
                tip: !root.built ? ""
                    : waiting ? qsTr("Waiting for the console's next full picture to start the file…")
                    : recording ? qsTr("Recording to %1. Click or press F10 to stop.").arg(root.cur.capture.recordingFile)
                    : qsTr("Record the stream (F10) into %1. The file keeps the stream's own quality, with no "
                           + "re-encoding: set it with the resolution and bitrate. Right-click opens the folder.")
                        .arg(root.cur.capture.folder)
                onClicked: root.cur.capture.toggleRecording()
                onRightClicked: root.cur.capture.openFolder()
                Pulse {
                    visible: recordButton.waiting
                    anchors.right: parent.right
                    anchors.top: parent.top
                    tone: Theme.onStage
                }
            }
            Divider { visible: transfersButton.visible }

            // ── The transfers: over the picture in full screen, the side
            // panel otherwise (F9).
            HudButton {
                id: transfersButton
                foldAt: 4
                iconName: "arrow-up-down"
                tip: window.streamFullscreen ? qsTr("Transfers over the picture (F9)") : qsTr("Transfers (F9)")
                onClicked: window.togglePanel()
            }
            Divider {}

            // ── The end: rest mode (asked first), and End the session last.
            HudButton {
                id: restButton
                danger: true
                iconName: "moon"
                tip: qsTr("Put the console in rest mode")
                onClicked: restDialog.ask(root.cur)
            }
            HudButton {
                id: endButton
                danger: true
                wordsOffAt: 3
                iconName: "power"
                text: qsTr("End the session")
                onClicked: root.cur.stopStream()
            }
        }
    }
    // The picture's shape, in a word.
    readonly property string aspectWord: app.streamAspect === "4:3" ? "4:3"
                                       : app.streamAspect === "fill" ? qsTr("Fill") : "16:9"


    HoverHandler { id: streamHover }
    // Only while a picture is up: declared after the cards, it would take their hover.
    MouseArea { id: streamBar; anchors.fill: videoStage; enabled: root.streaming; hoverEnabled: true; acceptedButtons: Qt.NoButton }

    // Keyboard map, because nobody guesses that V is the triangle.
    GlassDialog {
        id: keysDialog
        size: "large"
        height: Math.min(Theme.dialogMaxHeight, parent ? parent.height - 2 * Theme.space6 : Theme.dialogMaxHeight)
        eyebrow: qsTr("Remote Play")
        title: qsTr("Keyboard map")
        // While waiting for a new key, Esc cancels the choice and does not
        // close the window.
        closePolicy: keyboardMap.chosen.length > 0 || keyboardMap.padChosen.length > 0
                     ? Popup.NoAutoClose : Popup.CloseOnEscape | Popup.CloseOnPressOutside
        // Open, the window reads the controller (even without a session) and
        // the keyboard, so what is pressed lights up in the drawings.
        onOpened: {
            if (root.built)
                stream.setInputPreview(true)
            keyboardMap.forceActiveFocus()
            // From the top: the hint says what to do.
            keysScroll.contentItem.contentY = 0
        }
        onClosed: {
            keyboardMap.editing = false
            keyboardMap.pressedKeys = ({})
            if (root.built)
                stream.setInputPreview(false)
        }

        footer: GlassDialog.Footer {
            leading: StyledButton {
                visible: root.built && keyboardMap.editing
                text: qsTr("Reset")
                subtle: true
                ToolTip.visible: hovered
                ToolTip.delay: Theme.tooltipDelay
                ToolTip.text: qsTr("Go back to the default keys and controller buttons")
                onClicked: {
                    keyboardMap.chosen = ""
                    keyboardMap.padChosen = ""
                    stream.resetKeyBindings()
                }
            }
            StyledButton {
                visible: root.built
                text: keyboardMap.editing ? qsTr("Done") : qsTr("Change keys")
                iconName: keyboardMap.editing ? "check" : "pencil"
                primary: keyboardMap.editing
                onClicked: keyboardMap.editing = !keyboardMap.editing
            }
        }

        contentItem: ScrollView {
            id: keysScroll
            clip: true
            ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
            contentWidth: availableWidth
            // Told outright, so the end is always in reach (see SettingsPage).
            contentHeight: keysColumn.implicitHeight
            // In the dialog's padding, as GlassDialog.Body's.
            ScrollBar.vertical: ThemedScrollBar {
                parent: keysScroll.parent
                x: keysScroll.x + keysScroll.width + Math.round((Theme.dialogPadding - width) / 2)
                y: keysScroll.y
                height: keysScroll.height
                policy: keysScroll.contentHeight > keysScroll.height ? ScrollBar.AlwaysOn : ScrollBar.AlwaysOff
            }

            ColumnLayout {
                id: keysColumn
                width: keysScroll.availableWidth
                spacing: Theme.space4

                // On the keyboard's column too: one left edge down the body.
                Text {
                    textFormat: Text.PlainText
                    Layout.leftMargin: keyboardMap.Layout.leftMargin
                    Layout.preferredWidth: keyboardMap.width
                    wrapMode: Text.WordWrap
                    color: Theme.textSecondary
                    font: Theme.typeBody
                    lineHeightMode: Text.FixedHeight
                    lineHeight: Theme.lineBody
                    text: {
                        if (!root.built)
                            return ""
                        if (stream.gamepadName.length > 0)
                            return qsTr("Controller connected: %1. The keyboard works too:")
                                .arg(stream.gamepadName)
                        return qsTr("No controller connected — plug one in over USB and it is "
                                    + "picked up on its own. Meanwhile, the keyboard:")
                    }
                }

                // Named layouts of the controller (and the keyboard, if asked).
                // On the keyboard's column, so the two start on one edge.
                ControllerProfiles {
                    visible: root.built
                    Layout.leftMargin: keyboardMap.Layout.leftMargin
                    Layout.preferredWidth: keyboardMap.width
                }

                // The keyboard above; below it the controller and, beside it,
                // what the key does: the eye goes down from the key to the
                // button and across to the text, and nothing hides under the
                // dialog's edge.
                // Centred by hand, rounded: an odd difference lands on half pixels.
                KeyboardMap {
                    id: keyboardMap
                    Layout.leftMargin: Math.round((keysColumn.width - Layout.preferredWidth) / 2)
                    Layout.preferredWidth: Math.min(keysColumn.width, implicitWidth)
                    Layout.preferredHeight: implicitHeight
                }

                Item {
                    Layout.leftMargin: Math.round((keysColumn.width - implicitWidth) / 2)
                    implicitWidth: sketch.width + Theme.space6 + explanation.width
                    implicitHeight: sketch.height

                    ControllerSketch {
                        id: sketch
                        width: 280
                        height: 211
                        highlight: keyboardMap.highlight
                        lit: keyboardMap.litTargets
                        // With a controller connected, its buttons can be moved
                        // by clicking one here and pressing the new one on it.
                        clickable: keyboardMap.editing && root.built && stream.gamepadName.length > 0
                        onActionClicked: (action) => keyboardMap.choosePad(action)
                    }

                    Rectangle {
                        id: explanation
                        x: sketch.width + Theme.space6
                        y: Math.round((parent.height - height) / 2)
                        width: Math.min(Theme.listRowWidth / 2, keysColumn.width - x)
                        // Fixed height for a few lines: the box must not jump in
                        // size every time the mouse moves from key to key.
                        height: 96
                        // A well in the dialog: sunken while it only explains,
                        // in the accent once it says what the key does.
                        radius: Theme.radiusCard
                        readonly property bool full: keyboardMap.message.length > 0
                        color: full ? Theme.accentSubtle : Theme.surfaceSunken
                        border.width: Theme.hairline
                        border.color: full ? Theme.alpha(Theme.accent, 0.6) : Theme.strokeSubtle
                        Behavior on color { ColorAnimation { duration: Theme.fast } }

                        Text {
                            textFormat: Text.PlainText
                            anchors.fill: parent
                            anchors.leftMargin: Theme.space4
                            anchors.rightMargin: Theme.space4
                            horizontalAlignment: Text.AlignHCenter
                            verticalAlignment: Text.AlignVCenter
                            wrapMode: Text.WordWrap
                            elide: Text.ElideRight
                            maximumLineCount: parent.full ? 5 : 6
                            color: parent.full ? Theme.textPrimary : Theme.textSecondary
                            font: parent.full ? Theme.typeBodyStrong : Theme.typeCaption
                            text: parent.full ? keyboardMap.message
                                : keyboardMap.editing
                                  ? (root.built && stream.gamepadName.length > 0
                                     ? qsTr("Keyboard: click a key, then press the new one. Controller: "
                                            + "click a button on the drawing, then press it on your "
                                            + "controller. Taken already? The two swap.")
                                     : qsTr("Click the key you want to change, then press the new key. "
                                            + "If it already does something, the two swap."))
                                  : qsTr("Press a key or a controller button and both light up. Hover "
                                         + "over a key to see which button it presses.")
                        }
                    }
                }

                Text {
                    textFormat: Text.PlainText
                    visible: keyboardMap.padChanges.length > 0
                    Layout.leftMargin: keyboardMap.Layout.leftMargin
                    Layout.preferredWidth: keyboardMap.width
                    wrapMode: Text.WordWrap
                    text: qsTr("Controller buttons changed: %1").arg(keyboardMap.padChanges)
                    color: Theme.textSecondary
                    font: Theme.typeCaption
                    lineHeightMode: Text.FixedHeight
                    lineHeight: Theme.lineCaption
                }
            }
        }
    }

    // Screenshots only.
    Timer {
        running: typeof demoKeys !== "undefined" && demoKeys
        interval: 1500
        // As if the mouse were over P: the screenshot shows the link between
        // the key and the lit button on the controller.
        onTriggered: {
            keysDialog.open()
            keyboardMap.hoverHighlight = "ps"
            keyboardMap.description = "P — " + keyboardMap.actions["ps"].name
        }
    }

    // The other consoles in the list: ask how they are from time to time,
    // while there is no session (the one in use is already watched by the stream).
    Timer {
        running: root.built && !root.streaming && app.consoles.length > 1
        interval: 8000
        repeat: true
        triggeredOnStart: true
        onTriggered: {
            var others = []
            var items = app.consoles
            for (var i = 0; i < items.length; ++i)
                if (!items[i].active)
                    others.push(items[i].address)
            stream.probeConsoles(others)
        }
    }

    // Every console's FTP, from time to time: the other consoles' cards
    // learn whether to offer it (the one in use is checked by the
    // services), and each card which enabler its console runs.
    Timer {
        running: !root.streaming && app.consoles.length > 0
        interval: 10000
        repeat: true
        triggeredOnStart: true
        onTriggered: {
            var all = []
            var items = app.consoles
            for (var i = 0; i < items.length; ++i)
                all.push(items[i].address)
            app.probeFtp(all)
        }
    }

    // Rest mode ends the session and the console stops answering until it
    // is woken, so it asks first, naming the console, with Cancel first.
    ConfirmDialog {
        id: restDialog
        objectName: "restDialog"
        function ask(ctrl) {
            payload = ctrl
            heading = qsTr("Put %1 in rest mode?").arg(root.consoleNameOf(ctrl ? ctrl.address : ""))
            // What users report on a PS5 with firmware 14.x ("" on any other).
            warning = ctrl && ctrl.consolePs5 ? app.restModeWarning(ctrl.address) : ""
            open()
        }
        body: qsTr("The session ends and the console enters rest mode, like choosing it in its power menu. "
                   + "Anything unsaved in the game is lost. Wake it again from its card.")
              + (payload && payload.consolePs5
                 ? "\n\n" + qsTr("Close the game completely first: going to the home screen is not enough. With a game "
                                 + "from a fake package open or suspended, the PS5 may crash when it wakes and lose "
                                 + "the jailbreak.") : "")
        confirmText: qsTr("Rest mode")
        confirmIcon: "moon"
        // The session the request goes through (the focused one with two).
        onConfirmed: (ctrl) => { if (ctrl) ctrl.restConsole() }
    }

    AddConsoleDialog {
        id: addConsoleDialog
        objectName: "addConsoleDialog"
        onAboutToShow: root.commitForget(true) // the one just forgotten can be added again
    }

    // Each console that answers gets its type stored (PS4 or PS5), so
    // the card shows it even when the console is off.
    Connections {
        target: root.built ? stream : null
        function onConsoleChanged() {
            if (root.consoleState === "ready" || root.consoleState === "standby")
                // Remote Play's console: while a session holds one, another
                // can be in use, and must not take this one's type and host-id.
                app.rememberConsoleType(stream.address, stream.consolePs5, stream.hostId)
        }
        // One-click connect found the console unregistered: registration is
        // opened instead of a message telling you to open it.
        function onRegistrationNeeded() { root.register(true) }
        // Registered: nothing more to do in the dialog. Back to the cards,
        // with the console just registered lit for a moment.
        function onRegistrationSucceeded() {
            var go = root.connectAfterRegister
            root.connectAfterRegister = false
            registerDialog.close()
            if (go)
                Qt.callLater(root.connectConsole)
            root.spotlightAddress = app.consoleAddress
            spotlightTimer.restart()
            root.registeredHere()
        }
        function onConsoleStatesChanged() {
            var stateList = stream.consoleStates
            for (var address in stateList) {
                var e = stateList[address]
                if (e.state === "ready" || e.state === "standby")
                    app.rememberConsoleType(address, e.ps5, e.hostId || "")
            }
        }
    }

    // ───────────────────────────── registration
    StreamRegisterDialog {
        id: registerDialog
        onClosed: root.connectAfterRegister = false
    }
    // Registering from the card's main button, or because a connection found
    // the console not registered: once the console accepts, it goes straight
    // on to connect. "Register this PC again" only registers.
    property bool connectAfterRegister: false
    function register(thenConnect) {
        connectAfterRegister = thenConnect
        registerDialog.open()
    }

    AccountPickerDialog {
        id: accountPicker
        onChosen: function (accountId) {
            stream.useAccount(accountId)
            stream.connectOneClick()
        }
    }

    // The card the eye should go to after registering.
    property string spotlightAddress: ""
    Timer {
        id: spotlightTimer
        interval: 4000
        onTriggered: root.spotlightAddress = ""
    }

    // Screenshots only.
    Timer {
        running: typeof demoRegister !== "undefined" && demoRegister
        interval: 1500
        onTriggered: registerDialog.open()
    }

    // The PIN the console asks for to sign in to the account — not the
    // registration one.
    GlassDialog {
        id: loginPinDialog
        property bool incorrect: false
        // The session that asked (the first or the second at once).
        property var asker: null
        // A 4-digit passcode is that console's from now on: the next
        // connection sends it by itself, without this dialog.
        function send(pin) {
            var ctrl = asker ? asker : stream
            ctrl.sendLoginPin(pin)
            if (/^[0-9]{4}$/.test(pin))
                app.setConsolePin(ctrl.address, pin)
            close()
        }
        size: "small"
        eyebrow: qsTr("Remote Play")
        title: qsTr("Console PIN")
        onOpened: loginPinField.forceActiveFocus()

        contentItem: ColumnLayout {
            spacing: Theme.space3
            Text {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                text: loginPinDialog.incorrect
                      ? qsTr("The console refused that PIN. Type the right one: it replaces the one saved "
                             + "for this console.")
                      : loginPinDialog.asker && loginPinDialog.asker.accountName.length > 0
                        ? qsTr("The console is asking for the login PIN of %1.").arg(loginPinDialog.asker.accountName)
                        : qsTr("The console is asking for the account's login PIN.")
                color: loginPinDialog.incorrect ? Theme.errorText : Theme.textSecondary
                font: Theme.typeBody
                lineHeightMode: Text.FixedHeight
                lineHeight: Theme.lineBody
            }
            StyledField {
                id: loginPinField
                Layout.fillWidth: true
                echoMode: TextInput.Password
                inputMethodHints: Qt.ImhDigitsOnly
                onAccepted: if (text.length > 0) loginPinDialog.send(text)
            }
        }

        footer: GlassDialog.Footer {
            StyledButton {
                text: qsTr("Cancel")
                onClicked: loginPinDialog.close()
            }
            StyledButton {
                text: qsTr("Send")
                primary: true
                enabled: loginPinField.text.length > 0
                onClicked: loginPinDialog.send(loginPinField.text)
            }
        }
    }

    Connections {
        target: root.built ? stream : null
        function onLoginPinRequested(incorrect) {
            loginPinDialog.asker = stream
            loginPinDialog.incorrect = incorrect
            loginPinField.text = ""
            loginPinDialog.open()
        }
    }
    // The second session: its own console's PIN, through the same dialog; and
    // since it has no card, an unregistered console is said in a notice.
    Connections {
        target: root.has2 ? stream2 : null
        function onLoginPinRequested(incorrect) {
            loginPinDialog.asker = stream2
            loginPinDialog.incorrect = incorrect
            loginPinField.text = ""
            loginPinDialog.open()
        }
        function onRegistrationNeeded() {
            toast.show(qsTr("Register this PC on that console first, from its card, then connect a second session."), true)
        }
    }
}
