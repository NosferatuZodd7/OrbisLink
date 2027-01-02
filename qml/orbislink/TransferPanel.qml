// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The installs panel: every job of the app as one list — the queue's
// packages, the PS1/PS2 conversions (one row each from the disc to the
// console), the homebrew store's installs, the console library's jobs and
// the copies to this PC. Sections Under way, Waiting and Finished, each job
// a list row (JobCard) with its track while it goes. At the foot, the whole
// batch while it goes (what is left, how fast, how far), "All done" after.
// It sits in the transfers pane, which draws the surface and the header
// (with Pause): no panel here. The counts (runningCount + waitingCount) are
// the ones every badge of the app shows.
//
// The list's rows only say which card goes where ({ key, kind, section,
// head — the first of its section, which carries the section's title });
// what each card shows is in `cardData`, made again at every change. When
// the order changes the rows move, so a card — and its animations — is
// never made again because another one changed.
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

Item {
    id: root

    ListModel { id: cards }
    readonly property alias model: cards
    // key → { kind, group, weight, fraction, failed, thumb, and the job's own
    // data: r (a queue task), c and j (a conversion and its journey), job }
    property var cardData: ({})
    property int runningCount: 0
    property int waitingCount: 0
    property int finishedCount: 0
    // What the other devices say counts too: with nothing here, the queue's tab shows for it.
    readonly property int othersCount: app.otherDevices.length + (app.otherDevicesUnsure ? 1 : 0)
    readonly property int cardCount: cards.count + othersCount
    // Something under way or waiting: the count every badge shows.
    readonly property int activeCount: runningCount + waitingCount
    readonly property bool busy: activeCount > 0
    // The queue's own packages under way or waiting: what Pause acts on.
    property int taskActive: 0

    // The order the cards came in, and the order they finished in.
    property var firstSeen: ({})
    property int seenCounter: 0
    property var finishedOrder: ({})
    property int finishCounter: 0

    // The footer's figures: the batch is every card since the queue last had
    // nothing to do — the ones done since count too, so its size stays put
    // while it goes (one that fails or is cancelled leaves it).
    property var batch: ({})
    property real batchTotal: 0
    property real batchDone: 0
    property real speed: 0
    // The batch's bytes done per second, smoothed over the last seconds: the
    // time left comes from it.
    property real rate: 0
    property real sampledDone: -1
    property real sampledAt: 0
    readonly property real fraction: batchTotal > 0 ? Math.max(0, Math.min(1, batchDone / batchTotal)) : 0
    readonly property real secondsLeft: rate > 1 && batchTotal > batchDone ? (batchTotal - batchDone) / rate : -1

    Timer {
        id: rebuildTimer
        interval: 40
        onTriggered: root.rebuild()
    }
    function scheduleRebuild() {
        if (!rebuildTimer.running)
            rebuildTimer.start()
    }
    Connections {
        target: app.queue
        function onRowsChanged() { root.scheduleRebuild() }
    }
    Connections {
        target: games
        function onConversionsChanged() { root.scheduleRebuild() }
    }
    Connections {
        target: consoleLibrary
        function onJobsChanged() { root.scheduleRebuild() }
    }
    Connections {
        target: typeof store !== "undefined" ? store : null
        ignoreUnknownSignals: true
        function onJobsChanged() { root.scheduleRebuild() }
    }
    Connections {
        target: shelf
        function onCoversChanged() { root.scheduleRebuild() }
    }
    Component.onCompleted: rebuild()

    // How fast the batch goes: sampled each second while there is work.
    Timer {
        running: root.busy
        interval: 1000
        repeat: true
        onTriggered: root.sample()
    }
    onBusyChanged: {
        rate = 0
        sampledDone = -1
    }
    function sample() {
        var now = Date.now()
        if (sampledDone >= 0 && now > sampledAt) {
            var instant = (batchDone - sampledDone) / ((now - sampledAt) / 1000)
            if (instant >= 0)
                rate = rate > 0 ? 0.85 * rate + 0.15 * instant : instant
        }
        sampledDone = batchDone
        sampledAt = now
    }

    // ── the cards, from every job ────────────────────────────────────────
    function rebuild() {
        var items = []
        var data = {}
        var followed = {}
        var speed = 0
        var i, key

        var convs = games.conversions
        for (i = 0; i < convs.length; ++i) {
            var c = convs[i]
            var j = journey(c)
            if (j.taskId.length > 0)
                followed[j.taskId] = true
            var cRunning = !j.finished && (c.state === "converting"
                           || ((j.stage === "sending" || j.stage === "installing") && !j.waiting))
            key = "c" + c.id
            if (c.state === "converting")
                speed += c.bytesPerSecond || 0
            data[key] = {
                kind: "conversion", c: c, j: j,
                group: j.finished ? 2 : cRunning ? 0 : 1, source: 0, order: i,
                weight: c.size > 0 ? c.size : (c.bytesTotal || 0),
                fraction: j.done ? 1 : stepsFraction(j.steps),
                failed: j.stage === "error" || j.stage === "cancelled",
                thumb: { title: c.title || "", picture: shelf.coverRevision >= 0
                                ? shelf.cover(c.platform || "", c.serial || "") : "",
                         icon: c.kind === "pack" ? "package" : c.kind === "extract" ? "archive" : "disc",
                         stage: j.stage, percent: j.percent, waiting: j.waiting, text: j.text }
            }
            items.push(key)
        }

        var rows = app.queue.rows
        for (i = 0; i < rows.length; ++i) {
            var r = rows[i]
            speed += r.active ? (r.bytesPerSecond || 0) : 0
            if (r.superseded || followed[r.taskId])
                continue
            key = "t" + r.taskId
            var tStage = taskStage(r)
            data[key] = {
                kind: "task", r: r,
                group: r.active ? 0 : r.state === "pending" ? 1 : 2, source: 1, order: i,
                weight: r.totalBytes || 0,
                fraction: r.state === "completed" ? 1 : (r.percent || 0) / 100,
                failed: r.state === "error" || r.state === "cancelled",
                thumb: { title: r.title, picture: r.iconSource || "", icon: "package",
                         stage: tStage, percent: r.percent, waiting: r.state === "pending",
                         text: r.stateLabel }
            }
            items.push(key)
        }

        var library = consoleLibrary.jobs
        for (i = 0; i < library.length; ++i) {
            var l = library[i]
            var lWorking = l.state === "working"
            key = "l" + l.id
            if (lWorking)
                speed += l.bytesPerSecond || 0
            data[key] = {
                kind: "library", job: l,
                group: lWorking ? (l.queued ? 1 : 0) : 2, source: 2, order: i,
                weight: l.kind === "copy" ? (l.bytesTotal || 0) : 0,
                fraction: l.state === "done" ? 1 : (l.percent || 0) / 100,
                failed: l.state === "error" || l.state === "cancelled",
                thumb: { title: l.name || "", picture: l.icon ? l.icon.toString() : "", icon: libraryIcon(l),
                         stage: jobStage(l, l.kind === "copy" ? "receiving" : "installing"),
                         percent: l.percent || 0, waiting: lWorking && l.queued === true, text: l.stageText || "" }
            }
            items.push(key)
        }

        var storeJobs = typeof store !== "undefined" && store ? store.jobs : []
        for (i = 0; i < storeJobs.length; ++i) {
            var s = storeJobs[i]
            key = "s" + s.id
            if (s.state === "working")
                speed += s.bytesPerSecond || 0
            data[key] = {
                kind: "store", job: s,
                group: s.state === "working" ? 0 : 2, source: 3, order: i,
                weight: s.bytesTotal || 0,
                fraction: s.state === "done" ? 1 : (s.percent || 0) / 100,
                failed: s.state === "error" || s.state === "cancelled",
                thumb: { title: s.name || "", picture: s.icon ? s.icon.toString() : "", icon: "store",
                         stage: jobStage(s, "installing"), percent: s.percent || 0, waiting: false,
                         text: s.stageText || "" }
            }
            items.push(key)
        }

        // When each came, and when each finished.
        var seen = firstSeen
        var finished = finishedOrder
        var present = {}
        var running = 0, waiting = 0, over = 0, tasks = 0
        for (i = 0; i < items.length; ++i) {
            key = items[i]
            present[key] = true
            if (seen[key] === undefined)
                seen[key] = ++seenCounter
            var group = data[key].group
            if (group === 2 && finished[key] === undefined)
                finished[key] = ++finishCounter
            else if (group !== 2 && finished[key] !== undefined)
                delete finished[key]
            if (group !== 2 && data[key].kind === "task")
                ++tasks
            if (group === 0) ++running
            else if (group === 1) ++waiting
            else ++over
        }
        for (key in seen)
            if (!present[key])
                delete seen[key]
        for (key in finished)
            if (!present[key])
                delete finished[key]

        // Under way first, then waiting (each kind of job in its own order),
        // then the finished ones, the latest first.
        items.sort(function (a, b) {
            var da = data[a], db = data[b]
            if (da.group !== db.group)
                return da.group - db.group
            if (da.group === 2)
                return finished[b] - finished[a]
            if (da.source !== db.source)
                return da.source - db.source
            return da.order - db.order
        })

        // The batch.
        var members = batch
        if (running + waiting === 0)
            members = {}
        else {
            for (i = 0; i < items.length; ++i)
                if (data[items[i]].group !== 2)
                    members[items[i]] = true
            for (key in members)
                if (!present[key] || data[key].failed)
                    delete members[key]
        }
        var total = 0, done = 0
        for (key in members) {
            var d = data[key]
            total += d.weight
            done += d.weight * Math.max(0, Math.min(1, d.fraction))
        }

        cardData = data
        runningCount = running
        waitingCount = waiting
        finishedCount = over
        taskActive = tasks
        batch = members
        batchTotal = total
        batchDone = done
        root.speed = speed

        // The rows: those gone go, the others move to their place.
        for (i = cards.count - 1; i >= 0; --i)
            if (!present[cards.get(i).key])
                cards.remove(i)
        var previous = ""
        for (i = 0; i < items.length; ++i) {
            key = items[i]
            var section = data[key].group === 0 ? "running" : data[key].group === 1 ? "waiting" : "finished"
            var head = section !== previous
            previous = section
            var at = -1
            for (var k = i; k < cards.count; ++k)
                if (cards.get(k).key === key) {
                    at = k
                    break
                }
            if (at < 0)
                cards.insert(i, { key: key, kind: data[key].kind, section: section, head: head })
            else {
                if (at !== i)
                    cards.move(at, i, 1)
                if (cards.get(i).section !== section)
                    cards.setProperty(i, "section", section)
                if (cards.get(i).head !== head)
                    cards.setProperty(i, "head", head)
            }
        }
    }

    // How far through its steps a conversion is, from 0 to 1.
    function stepsFraction(steps) {
        if (!steps || steps.length === 0)
            return 0
        var sum = 0
        for (var i = 0; i < steps.length; ++i)
            sum += Math.max(0, Math.min(100, steps[i].percent || 0))
        return sum / (100 * steps.length)
    }
    // A queue task's place on the way, as StageLoader says it.
    function taskStage(r) {
        if (r.state === "completed")
            return "done"
        if (r.state === "error" || r.state === "cancelled")
            return r.state
        return r.install ? "installing" : "sending"
    }
    function jobStage(job, under) {
        return job.state === "done" ? "done" : job.state === "error" ? "error"
             : job.state === "cancelled" ? "cancelled" : under
    }
    function libraryIcon(job) {
        return job.kind === "copy" ? (job.itemKind === "folder" ? "folder" : job.itemKind === "file" ? "file" : "laptop")
             : job.kind === "uninstall" ? "trash"
             : job.itemKind === "folder" ? "folder" : "package"
    }

    // nexHEN's states in words; one it adds later, as it says it.
    function nexHenStateText(state) {
        return state === "waiting" ? qsTr("Waiting")
             : state === "paused" ? qsTr("Paused")
             : state === "uploading" ? qsTr("Receiving")
             : state === "installing" ? qsTr("Installing")
             : state === "done" ? qsTr("Installed")
             : state === "error" ? qsTr("Failed")
             : state
    }

    // Every finished card, of every kind, off the panel.
    function clearFinished() {
        app.clearFinishedTasks()
        games.clearFinishedConversions()
        consoleLibrary.clearFinishedJobs()
        if (typeof store !== "undefined" && store)
            store.clearFinishedJobs()
    }

    // The pause and resume of the queue's packages (the pane's header has it).
    // Waiting for the installer is not a pause: that one can still be asked for.
    readonly property bool paused: app.queuePaused && !app.waitingForInstaller && !app.waitingForFtp
    function togglePause() {
        if (paused)
            app.resumeQueue()
        else
            app.pauseQueue()
    }

    // A percentage, in the words of the interface's language.
    function percentText(value) {
        return qsTr("%1%").arg(Math.floor(Math.max(0, Math.min(100, value || 0))))
    }

    // The head of a section: its label (with its count when there are
    // several), and, over the finished ones, the button that clears them.
    component SectionHead: RowLayout {
        property string label: ""
        property int count: 0
        property bool clears: false
        implicitHeight: Theme.space8
        spacing: Theme.space2
        // On the rows' edges: the label over their pictures, the button
        // over their chips (ListRow's paddings).
        Eyebrow {
            Layout.alignment: Qt.AlignVCenter
            Layout.leftMargin: Theme.rowPadding
            text: parent.count > 1 ? qsTr("%1 · %2").arg(parent.label).arg(parent.count) : parent.label
        }
        Item { Layout.fillWidth: true }
        StyledButton {
            Layout.alignment: Qt.AlignVCenter
            Layout.rightMargin: Theme.space2
            visible: parent.clears
            chip: true
            subtle: true
            text: qsTr("Clear finished")
            onClicked: root.clearFinished()
        }
    }

    // A row's small round button.
    component RowButton: StyledToolButton {
        property string hint: ""
        chip: true
        Accessible.name: hint
        ToolTip.visible: hovered && hint.length > 0
        ToolTip.delay: Theme.tooltipDelay
        ToolTip.text: hint
    }

    // A running job's main action, labelled.
    component CancelButton: StyledButton {
        chip: true
        subtle: true
        text: qsTr("Cancel")
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: Theme.space2

        // The queue paused, or waiting for the console's installer: one
        // banner, with the way on and, for the installer, how to start one.
        Banner {
            id: queueNotice
            Layout.fillWidth: true
            visible: app.queuePaused
            objectName: "queueNotice"
            // A low window: the list keeps its room, and how to turn an
            // installer on is behind a button. The default window has room.
            readonly property bool brief: root.height < 480
            readonly property bool waits: app.waitingForInstaller || app.waitingForFtp
            tone: "warn"
            iconName: waits ? "refresh" : "pause"
            text: !app.waitingForInstaller
                  ? (app.pauseReason.length > 0 ? app.pauseReason : qsTr("Queue paused."))
                  : qsTr("Waiting for the console's installer: the install starts by itself once it answers.")
                    + (brief ? "" : "\n" + app.installerWays)
            StyledButton {
                chip: true
                text: queueNotice.waits ? qsTr("Try now") : qsTr("Resume")
                onClicked: app.resumeQueue()
            }
            StyledButton {
                visible: queueNotice.brief && app.waitingForInstaller
                chip: true
                subtle: true
                link: true
                text: qsTr("How to turn it on")
                onClicked: window.showInstallerHelp()
            }
        }

        // nexHEN's own queue on the console (its package server): what it
        // lists, with its own commands. On a PS5, only what others gave it.
        // Read every 2 s while the panel shows and nexHEN answers.
        Timer {
            running: root.visible && app.nexHenPresent
            interval: 2000
            repeat: true
            triggeredOnStart: true
            onTriggered: app.refreshNexHenQueue()
        }
        Item {
            Layout.fillWidth: true
            Layout.fillHeight: true

            Flickable {
                id: list
                anchors.fill: parent
                clip: true
                contentWidth: width
                contentHeight: column.implicitHeight
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: ThemedScrollBar { }

                // The rows in a column: placed again whenever one changes
                // size or place — a row that moves slides there.
                Column {
                    id: column
                    width: list.width
                    spacing: 0
                    move: Transition {
                        enabled: Theme.motion !== "off"
                        NumberAnimation { properties: "y"; duration: Theme.normal; easing.type: Easing.BezierSpline; easing.bezierCurve: Theme.ease }
                    }

                    // Over the rows and gone up with them: in a low window
                    // these would leave the list no room.
                    ColumnLayout {
                        id: consoleSide
                        width: parent.width
                        spacing: Theme.space2
                        visible: app.shadowMountSilent || nexHenPlate.asked

                        ShadowMountStartRow {
                            Layout.fillWidth: true
                        }

                        Plate {
                            id: nexHenPlate
                            readonly property bool asked: app.nexHenPresent && app.nexHenQueue.length > 0
                            Layout.fillWidth: true
                            visible: asked
                            implicitHeight: nexHenColumn.implicitHeight + 2 * Theme.space3

                            ColumnLayout {
                                id: nexHenColumn
                                anchors.left: parent.left
                                anchors.right: parent.right
                                anchors.top: parent.top
                                anchors.margins: Theme.space3
                                spacing: Theme.space1

                                RowLayout {
                                    Layout.fillWidth: true
                                    implicitHeight: Theme.space8
                                    Eyebrow {
                                        Layout.fillWidth: true
                                        text: qsTr("nexHEN's queue")
                                        wrapMode: Text.WordWrap
                                    }
                                    StyledButton {
                                        chip: true
                                        subtle: true
                                        text: qsTr("Clear finished")
                                        onClicked: app.nexHenQueueAction("clear", -1)
                                    }
                                }

                                Repeater {
                                    model: app.nexHenQueue
                                    delegate: ColumnLayout {
                                        required property var modelData
                                        readonly property string st: modelData.state || ""
                                        readonly property bool over: st === "done" || st === "error"
                                        Layout.fillWidth: true
                                        spacing: Theme.space1

                                        RowLayout {
                                            Layout.fillWidth: true
                                            implicitHeight: Theme.chipHeight
                                            spacing: Theme.space2
                                            ElideText {
                                                Layout.fillWidth: true
                                                text: modelData.label || ""
                                                elide: Text.ElideMiddle
                                            }
                                            RowButton {
                                                iconName: "pause"
                                                hint: qsTr("Pause")
                                                visible: st === "waiting" || st === "installing"
                                                onClicked: app.nexHenQueueAction("pause", modelData.id)
                                            }
                                            RowButton {
                                                iconName: "play"
                                                hint: qsTr("Resume")
                                                visible: st === "paused"
                                                onClicked: app.nexHenQueueAction("resume", modelData.id)
                                            }
                                            RowButton {
                                                iconName: "rotate-ccw"
                                                hint: qsTr("Try again")
                                                visible: over
                                                onClicked: app.nexHenQueueAction("retry", modelData.id)
                                            }
                                            RowButton {
                                                iconName: "close"
                                                hint: qsTr("Cancel")
                                                visible: !over
                                                onClicked: app.nexHenQueueAction("cancel", modelData.id)
                                            }
                                            RowButton {
                                                iconName: "trash"
                                                danger: true
                                                hint: qsTr("Remove from nexHEN's list")
                                                onClicked: app.nexHenQueueAction("remove", modelData.id)
                                            }
                                        }
                                        // Under the name, which keeps the row's width.
                                        RowLayout {
                                            spacing: Theme.space2
                                            // Its own word for a state this app does not know.
                                            Tag {
                                                text: root.nexHenStateText(st)
                                                tone: st === "done" ? "ok" : st === "error" ? "error" : st === "paused" ? "warn"
                                                    : st === "waiting" ? "neutral" : "accent"
                                            }
                                            Text {
                                                textFormat: Text.PlainText
                                                text: root.percentText(modelData.percent)
                                                color: Theme.textSecondary
                                                font: Theme.typeMonoSmall
                                            }
                                        }
                                        Text {
                                            textFormat: Text.PlainText
                                            Layout.fillWidth: true
                                            visible: (modelData.message || "").length > 0
                                            text: modelData.message || ""
                                            color: st === "error" ? Theme.errorText : Theme.textSecondary
                                            font: Theme.typeCaption
                                            wrapMode: Text.Wrap
                                        }
                                    }
                                }
                            }
                        }
                    }
                    Item {
                        width: 1
                        height: consoleSide.visible ? Theme.space2 : 0
                    }

                    Repeater {
                        model: cards

                        delegate: Column {
                            id: entry
                            required property int index
                            required property string key
                            required property string kind
                            required property string section
                            required property bool head
                            readonly property var d: root.cardData[key] || ({})
                            readonly property bool running: section === "running"
                            width: column.width

                            // The first row of a section carries its label:
                            // under way, waiting, finished (with the button
                            // that clears them).
                            // Room between a section and the next one's label.
                            Item {
                                width: 1
                                height: entry.head && entry.index > 0 ? Theme.space2 : 0
                            }
                            SectionHead {
                                visible: entry.head
                                width: parent.width
                                label: entry.section === "running" ? qsTr("Under way")
                                     : entry.section === "waiting" ? qsTr("Waiting") : qsTr("Finished")
                                count: entry.section === "running" ? root.runningCount
                                     : entry.section === "waiting" ? root.waitingCount : root.finishedCount
                                clears: entry.section === "finished"
                            }

                            Loader {
                                width: parent.width
                                sourceComponent: entry.kind === "conversion" ? conversionRow
                                               : entry.kind === "task" ? taskRow : jobRow
                            }

                            // A package of the queue.
                            Component {
                                id: taskRow
                                JobCard {
                                    readonly property var r: entry.d.r || ({})
                                    // Waiting for the console's installer: the
                                    // banner above says what to do; the row, one line. One of another console says why itself.
                                    readonly property bool installerWait: r.state === "pending" && app.waitingForInstaller && !r.console
                                    readonly property bool stops: r.state === "pending" || r.active === true
                                    title: r.title || ""
                                    meta: installerWait ? qsTr("Waiting for the installer") : (r.stateLabel || "")
                                    tone: r.state === "completed" ? "ok" : r.state === "error" ? "error"
                                        : installerWait ? "warn" : ""
                                    facts: [r.console, r.titleId, r.category, r.sizeText,
                                            r.firmware ? qsTr("FW %1").arg(r.firmware) : ""].filter(function (part) {
                                        return part && part.length > 0
                                    }).join(" · ")
                                    picture: r.iconSource ? r.iconSource : ""
                                    icon: "package"
                                    stage: entry.d.thumb ? entry.d.thumb.stage : ""
                                    percent: r.percent || 0
                                    waiting: r.state === "pending" || r.state === "validating"
                                    progress: r.active === true ? (r.percent || 0) / 100 : -1
                                    valueText: root.percentText(r.percent)
                                    fill: Theme.taskColor(r.state || "")
                                    speed: r.active === true && r.speedText !== "—" ? (r.speedText || "") : ""
                                    eta: r.active === true && r.etaText !== "—" ? (r.etaText || "") : ""
                                    warning: r.warning ? r.warning : ""
                                    note: r.note ? r.note : ""
                                    message: installerWait ? "" : (r.message || "")
                                    messageError: r.state === "error"

                                    StyledButton {
                                        objectName: "goOverOther"
                                        visible: r.heldByOther === true
                                        chip: true
                                        text: qsTr("Install anyway")
                                        onClicked: app.goOverOther(r.taskId)
                                    }
                                    RowButton {
                                        iconName: "arrow-up"
                                        hint: qsTr("Move up")
                                        onClicked: app.moveTaskUp(r.taskId)
                                        visible: r.state === "pending" && (r.canMoveUp || r.canMoveDown)
                                        enabled: r.canMoveUp === true
                                    }
                                    RowButton {
                                        iconName: "arrow-down"
                                        hint: qsTr("Move down")
                                        onClicked: app.moveTaskDown(r.taskId)
                                        visible: r.state === "pending" && (r.canMoveUp || r.canMoveDown)
                                        enabled: r.canMoveDown === true
                                    }
                                    RowButton {
                                        iconName: "rotate-ccw"
                                        hint: qsTr("Try again")
                                        onClicked: shelf.retryTask(r.taskId)
                                        visible: r.state === "error" || r.state === "cancelled"
                                    }
                                    CancelButton {
                                        visible: r.active === true
                                        onClicked: cancelDialog.ask(r)
                                    }
                                    RowButton {
                                        visible: r.active !== true
                                        iconName: "close"
                                        hint: stops ? qsTr("Cancel") : qsTr("Remove")
                                        onClicked: stops ? cancelDialog.ask(r) : app.removeTask(r.taskId)
                                    }
                                }
                            }

                            // A PS1/PS2 conversion (or a folder packed), from the
                            // disc to the console: its steps, the one under way
                            // with its track.
                            Component {
                                id: conversionRow
                                JobCard {
                                    id: conversionCard
                                    readonly property var c: entry.d.c || ({})
                                    readonly property var j: entry.d.j || ({ steps: [], text: "", stage: "", speed: "", eta: "",
                                                                             message: "", taskId: "", finished: false })
                                    readonly property bool moving: !j.finished && !j.waiting
                                                                  && (j.stage === "converting" || j.stage === "sending"
                                                                      || j.stage === "installing")
                                    title: c.title || ""
                                    meta: (c.platform === "ps2" ? "PS2" : c.platform === "ps1" ? "PS1"
                                          : c.platform === "ps5" ? "PS5" : "PS4") + " · " + (j.text || "")
                                    tone: j.done ? "ok" : j.stage === "error" ? "error" : ""
                                    facts: (c.transfer || {}).console || "" // only when it is not the one in use
                                    picture: entry.d.thumb ? entry.d.thumb.picture : ""
                                    icon: c.kind === "pack" ? "package" : c.kind === "extract" ? "archive" : "disc"
                                    stage: j.stage || ""
                                    percent: j.percent || 0
                                    waiting: j.waiting === true
                                    progress: entry.running && moving && steps.length === 0 ? (j.percent || 0) / 100 : -1
                                    steps: j.steps && j.steps.length > 1 ? j.steps : []
                                    speed: j.speed || ""
                                    eta: j.eta || ""
                                    note: [c.about || "", (c.transfer || {}).note || "", c.note || ""].filter(function (part) {
                                        return part.length > 0
                                    }).join("\n")
                                    message: j.message || ""
                                    messageError: j.goesOn !== true

                                    RowButton {
                                        // An archive stopped by its password: asked for here, then again.
                                        visible: c.state === "error" && c.needsPassword === true
                                        iconName: "lock"
                                        hint: c.wrongPassword ? qsTr("Type the password again") : qsTr("Type the password")
                                        onClicked: archivePassword.ask(c.title, c.wrongPassword, function (password) {
                                            games.retryWithPassword(c.id, password)
                                        })
                                    }
                                    RowButton {
                                        // The conversion itself again, or the send or install that failed.
                                        readonly property bool again: c.state === "error" || c.state === "cancelled"
                                        visible: again || (j.stage === "error" && (j.taskId || "").length > 0)
                                        iconName: "rotate-ccw"
                                        hint: qsTr("Try again")
                                        onClicked: again ? games.retryConversion(c.id) : shelf.retryTask(j.taskId)
                                    }
                                    RowButton {
                                        visible: c.state === "done"
                                        iconName: "folder-open"
                                        hint: qsTr("Open the folder")
                                        onClicked: games.openOutputFolder()
                                    }
                                    CancelButton {
                                        visible: !j.finished && entry.running
                                        onClicked: conversionCard.stop()
                                    }
                                    RowButton {
                                        visible: j.finished || !entry.running
                                        iconName: "close"
                                        hint: j.finished ? qsTr("Remove") : qsTr("Cancel")
                                        onClicked: conversionCard.stop()
                                    }
                                    function stop() {
                                        if (c.state === "waiting" || c.state === "converting")
                                            games.cancelConversion(c.id)
                                        else if (!j.finished && (j.taskId || "").length > 0)
                                            app.cancelTask(j.taskId)
                                        else
                                            games.removeConversion(c.id)
                                    }
                                }
                            }

                            // A homebrew store install, or what the console library set
                            // going (a copy to this PC, a move, an uninstall).
                            Component {
                                id: jobRow
                                JobCard {
                                    readonly property var job: entry.d.job || ({})
                                    readonly property bool fromStore: entry.kind === "store"
                                    readonly property bool working: job.state === "working"
                                    readonly property bool measured: job.percent !== undefined && job.percent !== null
                                    // A store install, or a copy to this PC, stops from here.
                                    readonly property bool cancellable: fromStore ? store.stage !== "remove" : job.kind === "copy"
                                    title: job.name || ""
                                    // A store's package is downloaded here, then the queue installs it.
                                    meta: fromStore
                                          ? (job.state === "done"
                                             ? (job.kind === "remove" ? qsTr("Removed")
                                                : job.kind === "download" ? qsTr("Downloaded") : qsTr("Installed"))
                                             : job.state === "error" ? qsTr("Failed")
                                             : job.state === "cancelled" ? qsTr("Cancelled")
                                             : (job.stageText || "").length > 0 ? job.stageText
                                             : job.kind === "remove" ? qsTr("Removing")
                                             : job.kind === "download" ? qsTr("Downloading") : qsTr("Installing"))
                                          : (job.state === "error" ? qsTr("Failed")
                                             : job.state === "cancelled" ? (job.interrupted ? qsTr("Stopped") : qsTr("Cancelled"))
                                             : working && (job.stageText || "").length > 0 && !job.queued ? job.stageText
                                             : job.kind === "copy" ? (job.state === "done" ? qsTr("On this PC")
                                                                      : job.queued ? qsTr("Waiting") : qsTr("Copying"))
                                             : job.kind === "uninstall" ? (job.state === "done" ? qsTr("Uninstalled") : qsTr("Uninstalling"))
                                             : job.state === "done" ? qsTr("On the home screen") : qsTr("Moving"))
                                    tone: job.state === "done" ? "ok" : job.state === "error" ? "error" : ""
                                    facts: [job.console, job.version,
                                            entry.running ? (job.amountText || "") : ""].filter(function (part) {
                                        return part && part.length > 0
                                    }).join(" · ")
                                    picture: job.icon ? job.icon.toString() : ""
                                    icon: fromStore ? "store" : root.libraryIcon(job)
                                    stage: entry.d.thumb ? entry.d.thumb.stage : ""
                                    percent: job.percent || 0
                                    waiting: entry.d.thumb ? entry.d.thumb.waiting === true : false
                                    progress: entry.running && measured && (!fromStore || job.kind !== "remove")
                                              ? (job.percent || 0) / 100 : -1
                                    valueText: root.percentText(job.percent)
                                    speed: entry.running ? (job.speedText || "") : ""
                                    eta: entry.running ? (job.etaText || "") : ""
                                    files: working ? job.files || [] : []
                                    message: working ? "" : (job.message || "")
                                    messageError: job.state === "error"

                                    RowButton {
                                        // Any library job that failed goes again from its row.
                                        visible: !fromStore && (job.kind === "copy" || job.kind === "uninstall"
                                                                || job.kind === "mount")
                                                 && (job.state === "error" || job.state === "cancelled")
                                        iconName: "rotate-ccw"
                                        hint: qsTr("Try again")
                                        onClicked: consoleLibrary.retryJob(job.id)
                                    }
                                    RowButton {
                                        visible: !fromStore && job.kind === "copy" && job.state === "done"
                                        iconName: "folder-open"
                                        hint: qsTr("Open the folder")
                                        onClicked: consoleLibrary.openJobFolder(job.id)
                                    }
                                    CancelButton {
                                        visible: working && cancellable
                                        onClicked: fromStore ? store.cancel() : consoleLibrary.cancelJob(job.id)
                                    }
                                    RowButton {
                                        visible: !working
                                        iconName: "close"
                                        hint: qsTr("Remove")
                                        onClicked: fromStore ? store.removeJob(job.id) : consoleLibrary.removeJob(job.id)
                                    }
                                }
                            }
                        }
                    }

                    // What the TV or another PC has going on these consoles, as it says there. Only shown: it is
                    // stopped where it was begun.
                    Item {
                        width: 1
                        height: cards.count > 0 && root.othersCount > 0 ? Theme.space2 : 0
                    }
                    Column {
                        id: otherDevices
                        objectName: "otherDevices"
                        width: parent.width
                        visible: root.othersCount > 0
                        SectionHead {
                            width: parent.width
                            label: qsTr("On other devices")
                            count: app.otherDevices.length
                        }
                        Repeater {
                            model: app.otherDevices
                            JobCard {
                                required property var modelData
                                width: otherDevices.width
                                title: modelData.title
                                meta: (modelData.who === "tv" ? qsTr("The TV") : modelData.who === "pc" ? qsTr("Another PC") : qsTr("The phone"))
                                      + " · " + (modelData.silent ? qsTr("No news of it")
                                                 : modelData.state === "sending" ? qsTr("Sending")
                                                 : modelData.state === "installing" ? qsTr("Installing")
                                                 : modelData.state === "handed" ? qsTr("Handed to the console")
                                                 : modelData.state === "removing" ? qsTr("Removing")
                                                 : modelData.state === "paused" ? qsTr("Paused") : qsTr("Waiting"))
                                tone: modelData.silent ? "warn" : ""
                                facts: [modelData.console, modelData.titleId].filter(function (part) { return part.length > 0 }).join(" · ")
                                icon: modelData.who === "tv" ? "monitor" : modelData.who === "pc" ? "laptop" : "globe"
                                waiting: modelData.state === "waiting" || modelData.state === "paused"
                                percent: Math.max(0, modelData.percent)
                                progress: modelData.percent >= 0 && !waiting && !modelData.silent && modelData.state !== "handed" ? modelData.percent / 100 : -1
                                valueText: root.percentText(modelData.percent)
                            }
                        }
                        Text {
                            x: Theme.rowPadding
                            width: parent.width - 2 * Theme.rowPadding
                            visible: app.otherDevicesUnsure
                            textFormat: Text.PlainText
                            wrapMode: Text.Wrap
                            text: qsTr("It is not possible to know all that the other devices are doing on the console.")
                            color: Theme.textSecondary
                            font: Theme.typeCaption
                        }
                    }

                    // Nothing at all: the empty state, in the rows' place.
                    Item {
                        visible: root.cardCount === 0
                        width: parent.width
                        height: Math.max(emptyQueue.implicitHeight, list.height - y)
                        StateView {
                            id: emptyQueue
                            anchors.centerIn: parent
                            width: Math.min(parent.width - 2 * Theme.space4, Theme.stateViewWidth)
                            kind: "empty"
                            title: qsTr("The queue is empty")
                            text: qsTr("Drag .pkg files onto the window.")
                        }
                    }
                }
            }
        }

        // ── the foot: the whole batch while it goes; "All done" after ──
        Plate {
            Layout.fillWidth: true
            visible: cards.count > 0
            sunken: true
            implicitHeight: foot.implicitHeight + 2 * Theme.space3

            ColumnLayout {
                id: foot
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: parent.top
                anchors.margins: Theme.space3
                spacing: Theme.space1

                // While it goes: what is left to do, how fast, how far.
                RowLayout {
                    Layout.fillWidth: true
                    visible: root.busy
                    spacing: Theme.space2
                    ElideText {
                        Layout.fillWidth: true
                        text: qsTr("%n job(s) to go", "", root.runningCount + root.waitingCount)
                        font: Theme.typeLabel
                    }
                    Text {
                        textFormat: Text.PlainText
                        visible: root.speed >= 1
                        text: app.queue.bytesText(root.speed) + "/s"
                        color: Theme.textSecondary
                        font: Theme.typeMonoSmall
                    }
                }
                ProgressTrack {
                    Layout.fillWidth: true
                    visible: root.busy && root.batchTotal > 0
                    value: root.fraction
                    valueText: root.percentText(root.fraction * 100)
                }
                Text {
                    textFormat: Text.PlainText
                    Layout.fillWidth: true
                    // Whole: a long translation takes another line.
                    wrapMode: Text.WordWrap
                    visible: root.busy && root.batchTotal > 0
                    // No time left to tell while the queue waits for the installer.
                    text: (app.waitingForInstaller ? "" : (root.secondsLeft > 0 ? qsTr("about %1 left").arg(app.queue.durationText(root.secondsLeft))
                                                : qsTr("working out the time…")) + " · ")
                          + qsTr("%1 of %2 to go").arg(app.queue.bytesText(Math.max(0, root.batchTotal - root.batchDone)))
                                                         .arg(app.queue.bytesText(root.batchTotal))
                    color: Theme.textSecondary
                    font: Theme.typeCaption
                }

                // Nothing left to do: said so, with a check.
                RowLayout {
                    Layout.fillWidth: true
                    visible: !root.busy
                    spacing: Theme.space2
                    Icon {
                        name: "check-circle"
                        size: Theme.iconControl
                        color: Theme.okText
                    }
                    Text {
                        textFormat: Text.PlainText
                        text: qsTr("All done")
                        color: Theme.textPrimary
                        font: Theme.typeLabel
                    }
                    Text {
                        textFormat: Text.PlainText
                        Layout.fillWidth: true
                        wrapMode: Text.WordWrap
                        text: qsTr("Drag .pkg files onto the window.")
                        color: Theme.textSecondary
                        font: Theme.typeCaption
                        horizontalAlignment: Text.AlignRight
                    }
                }

                RowLayout {
                    visible: root.height >= 480 // in a low window the cards need the place; the Settings have it too
                    Layout.fillWidth: true
                    spacing: Theme.space2
                    ElideText {
                        Layout.fillWidth: true
                        text: qsTr("Files at the same time")
                        color: Theme.textSecondary
                        font: Theme.typeCaption
                    }
                    // Its note pops up: as text here it would take the cards' place in a low window.
                    FilesAtOnceCombo {
                        id: filesAtOnce
                        Layout.preferredWidth: 92
                        ToolTip.visible: hovered && !popup.visible
                        ToolTip.delay: Theme.tooltipDelay
                        ToolTip.text: note
                    }
                }
            }
        }
    }

    // Where a conversion is on its way: the step under way, its text, the
    // bars of every step and whether it is over.
    function journey(c) {
        var t = c.transfer || {}
        var send = !!c.send && !c.forgotten, install = !!c.install && !c.forgotten
        var stage = c.state === "done" ? (t.stage || "converted") : c.state
        var pct = function (v) { return Math.floor(v || 0) }
        var text = ""
        switch (stage) {
        case "waiting": text = c.kind === "extract" ? qsTr("Waiting to extract") : qsTr("Waiting to convert"); break
        case "converting":
            text = c.stage === "fetch" ? qsTr("Bringing it from the console… %1%").arg(pct(c.percent))
                 : c.stage === "converter" ? qsTr("Downloading the converter… %1%").arg(pct(c.percent))
                 : c.stage === "download" ? qsTr("Downloading the emulator files… %1%").arg(pct(c.percent))
                 : c.stage === "unpack" ? qsTr("Unpacking the emulator files… %1%").arg(pct(c.percent))
                 : c.stage === "cover" ? qsTr("Getting the cover…")
                 : c.stage === "digest" || c.stage === "finish"
                 ? qsTr("Signing… %1%").arg(pct(c.percent))
                 : c.kind === "join" || c.stage === "join" ? qsTr("Joining the parts… %1%").arg(pct(c.percent))
                 : c.kind === "extract" ? qsTr("Extracting… %1%").arg(pct(c.percent))
                 : c.image ? qsTr("Making the image… %1%").arg(pct(c.percent))
                 : c.kind === "pack" ? qsTr("Packing… %1%").arg(pct(c.percent))
                 : qsTr("Converting… %1%").arg(pct(c.percent)); break
        case "converted": text = !send ? (c.image ? qsTr("Image ready") : qsTr("Package ready"))
                                : c.image ? qsTr("Image made — sending next")
                                : c.kind === "join" ? qsTr("Parts joined — sending next")
                                : c.kind === "extract" ? qsTr("Extracted — sending next")
                                : c.kind === "pack" ? qsTr("Packed — sending next") : qsTr("Converted — sending next"); break
        case "sending":
            text = t.waiting ? qsTr("Waiting to send") : qsTr("Sending to the console… %1%").arg(pct(t.percent)); break
        case "sent": text = t.goesOn ? qsTr("The console is installing it") : qsTr("On the console"); break
        case "installing":
            text = t.waiting ? qsTr("Waiting to install") : qsTr("Installing… %1%").arg(pct(t.percent)); break
        case "installed": text = qsTr("Installed"); break
        case "cancelled": text = c.interrupted ? qsTr("Stopped when the app closed") : qsTr("Cancelled"); break
        default: text = qsTr("Failed")
        }
        // A step's bar is full once a later step has started.
        var order = ["converting", "sending", "installing"]
        var reached = stage === "waiting" || stage === "converting" ? 0
                    : stage === "converted" || stage === "sending" ? 1
                    : stage === "sent" || stage === "installing" ? 2
                    : stage === "installed" ? 3 : -1
        // Where it stopped: that step's bar is whole, in its colour, and the ones before it are done.
        var stoppedAt = c.state === "error" ? 0 : c.state === "cancelled" ? 0
                      : (t.stage === "error" || t.stage === "cancelled") ? (t.mode === "install" ? 2 : 1) : -1
        var stopped = stage === "cancelled" ? "stopped" : "error"
        var labels = [c.image ? qsTr("Image") : c.kind === "pack" ? qsTr("Pack") : c.kind === "join" ? qsTr("Join") : c.kind === "extract" ? qsTr("Extract") : qsTr("Convert"), qsTr("Send"),
                      qsTr("Install")]
        // Over, and well: the package made (and no more asked), on the
        // console, or installed. The card goes green.
        var done = stage === "installed" || stage === "sent" || (stage === "converted" && !send)
        var tones = done ? [Theme.ok, Theme.ok, Theme.ok] : [Theme.warn, Theme.accent, Theme.ok]
        var steps = []
        // Only the steps asked for: making it, sending it, installing it.
        var count = install || stage === "installing" || stage === "installed" ? 3
                  : send || stage === "sending" || stage === "sent" ? 2 : 1
        for (var i = 0; i < count; ++i) {
            var p = 0
            if (i < reached || i <= stoppedAt)
                p = 100
            else if (i === reached && i === 0)
                p = c.percent || 0
            else if (i === reached && stage === order[i])
                p = t.waiting ? 0 : (t.percent || 0)
            steps.push({ label: labels[i], percent: p,
                         tone: i !== stoppedAt ? tones[i] : stopped === "error" ? Theme.error : Theme.textTertiary,
                         state: i === stoppedAt ? stopped : p >= 100 || done ? "done"
                              : i === reached ? "current" : "todo" })
        }
        var finished = done || stage === "error" || stage === "cancelled"
        // How fast the step under way goes, where it moves bytes: from the
        // console, the emulator files, the image, the upload, the install.
        var moving = stage === "converting" || ((stage === "sending" || stage === "installing") && !t.waiting)
        var speed = !moving ? "" : stage === "converting" ? (c.speedText || "") : (t.speedText || "")
        var eta = !moving ? "" : stage === "converting" ? (c.etaText || "") : (t.etaText || "")
        var speedIcon = stage === "sending" ? "upload" : stage === "installing" ? "package"
                      : ["fetch", "download", "converter"].indexOf(c.stage) >= 0 ? "download" : "cpu"
        // Converted and on the way to the queue: it waits its turn there.
        var waiting = stage === "waiting" || t.waiting === true || (stage === "converted" && send)
        return { stage: done ? "done" : stage === "converted" && send ? "sending" : stage,
                 percent: stage === "converting" ? (c.percent || 0) : (t.percent || 0),
                 waiting: waiting,
                 text: text, steps: steps, finished: finished, done: done,
                 speed: speed, eta: eta, speedIcon: speedIcon,
                 taskId: t.taskId || "",
                 goesOn: t.goesOn === true && !c.message,
                 message: c.message && c.message.length > 0 ? c.message : (stage === "error" || t.goesOn || (stage === "cancelled" && t.fromConsole) ? (t.message || "") : "") }
    }

    ArchivePasswordDialog { id: archivePassword }

    // The same package on its way to more consoles: only this one's, or all of them. Else it is just cancelled.
    ConfirmDialog {
        id: cancelDialog
        objectName: "cancelDialog"
        property string here: ""
        function ask(row) {
            var others = app.alsoGoingTo(row.taskId)
            if (others.length === 0) {
                app.cancelTask(row.taskId)
                return
            }
            here = row.console || app.consoleName
            payload = row.taskId
            body = qsTr("%1 is also on its way to %2.").arg(row.title).arg(others.join(", "))
            open()
        }
        heading: qsTr("Cancel it on every console?")
        otherText: qsTr("Only on %1").arg(here)
        confirmText: qsTr("On all of them")
        onOtherChosen: (id) => app.cancelTask(id)
        onConfirmed: (id) => app.cancelEverywhere(id)
    }
}
