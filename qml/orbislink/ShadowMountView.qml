// SPDX-License-Identifier: AGPL-3.0-or-later
//
// ShadowMountPlus's page (experimental, ORBISLINK_WITH_SHADOWMOUNT): its
// games, with mount, move and uninstall where its API allows them; uploads
// to the drives it offers, through the transfers queue; and its settings,
// read only. Everything it says comes from the console: shown as plain text.
// A disabled action says why in words, not only in a tooltip.
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import QtQuick.Layouts

Item {
    id: root

    signal back()
    property bool framed: true

    readonly property bool found: shadowMount.state === "found"
    readonly property var job: shadowMount.job
    readonly property bool hasJob: job.ours !== undefined
    property int tab: 0
    // The upload being prepared: file: URLs of this PC, and where to.
    property var picked: []
    property string destination: ""
    readonly property var check: picked.length > 0 && destination.length > 0
                                 ? shadowMount.uploadCheck(picked, destination) : ({ problem: "", internal: false })

    readonly property string corruptionWarning: qsTr("ShadowMountPlus's authors warn that mounting images can cause "
        + "shutdown problems and data corruption, especially on the internal drive and on older firmware. Back up "
        + "your saves first (Save vault). An external USB drive is recommended.")

    // The page asks when it opens, and again each time it is shown.
    onVisibleChanged: if (visible) shadowMount.refresh()
    Component.onCompleted: if (visible) shadowMount.refresh()

    function driveName(drive) {
        switch (drive) {
        case "internal": return qsTr("internal drive")
        case "usb": return qsTr("USB drive")
        case "ext": return qsTr("extended storage")
        }
        return qsTr("other drive")
    }
    function sourceName(type) {
        switch (type) {
        case "folder": return qsTr("folder")
        case "image": return qsTr("image")
        case "pkg": return qsTr("installed package")
        }
        return type
    }
    // A drive as the Move menu and the Send to box show it.
    function placeText(place) {
        return place.path + "  ·  " + driveName(place.drive)
            + (place.available >= 0 ? "  ·  " + qsTr("%1 free").arg(app.queue.bytesText(place.available)) : "")
            + (place.readOnly ? "  ·  " + qsTr("read-only") : "")
    }
    // A job started elsewhere, by what it does (its API's operation names).
    function elsewhereText(job) {
        switch (job.operation) {
        case "move": return qsTr("%1 is being moved (started elsewhere)").arg(job.name)
        case "copy": return qsTr("%1 is being copied (started elsewhere)").arg(job.name)
        case "delete": return qsTr("%1 is being deleted (started elsewhere)").arg(job.name)
        case "unpack": return qsTr("%1 is being unpacked (started elsewhere)").arg(job.name)
        }
        return qsTr("ShadowMountPlus is busy with %1 (started elsewhere)").arg(job.name)
    }
    // External drives first: they are the ones recommended.
    function sortedDestinations() {
        var list = shadowMount.destinations.slice()
        list.sort(function (a, b) { return (a.drive === "internal") - (b.drive === "internal") })
        return list
    }
    function moveTargets(game) {
        var out = []
        var list = sortedDestinations()
        for (var i = 0; i < list.length; ++i)
            if (!list[i].readOnly && game.path.indexOf(list[i].path + "/") !== 0)
                out.push(list[i])
        return out
    }
    function fileName(url) {
        var text = decodeURIComponent(url.toString())
        while (text.length > 1 && text.charAt(text.length - 1) === "/")
            text = text.substring(0, text.length - 1)
        return text.substring(text.lastIndexOf("/") + 1)
    }
    function send() {
        if (root.check.internal) {
            internalConfirm.body = qsTr("%n item(s) go to %1 on the console's internal drive.", "", root.picked.length)
                                   .arg(root.destination)
            internalConfirm.payload = { urls: root.picked, destination: root.destination }
            internalConfirm.open()
            return
        }
        shadowMount.upload(root.picked, root.destination, false)
        root.picked = []
    }

    ConfirmDialog {
        id: uninstallConfirm
        objectName: "smpUninstallConfirm"
        confirmText: qsTr("Uninstall")
        onConfirmed: function (payload) { shadowMount.uninstall(payload.titleId, true) }
    }
    ConfirmDialog {
        id: moveConfirm
        objectName: "smpMoveConfirm"
        confirmText: qsTr("Move")
        onConfirmed: function (payload) { shadowMount.move(payload.titleId, payload.destination, true) }
    }
    // The first mount of a session: its authors' warning comes before it.
    ConfirmDialog {
        id: mountConfirm
        objectName: "smpMountConfirm"
        warning: root.corruptionWarning
        confirmText: qsTr("Mount")
        onConfirmed: function (payload) { shadowMount.mount(payload.titleId, true) }
    }
    ConfirmDialog {
        id: leftoversConfirm
        objectName: "smpLeftoversConfirm"
        confirmText: qsTr("Delete")
        onConfirmed: function (payload) { shadowMount.removeLeftovers(true) }
    }
    ConfirmDialog {
        id: internalConfirm
        objectName: "smpInternalConfirm"
        heading: qsTr("Send to the internal drive?")
        warning: root.corruptionWarning
        checkText: qsTr("I have a backup and want the internal drive anyway")
        confirmText: qsTr("Send")
        onConfirmed: function (payload) {
            shadowMount.upload(payload.urls, payload.destination, true)
            root.picked = []
        }
    }
    Menu {
        id: moveMenu
        objectName: "smpMoveMenu"
        property var game: ({})
        topPadding: Theme.space2
        bottomPadding: Theme.space2
        background: ShelfTile.MenuGlass { implicitWidth: Theme.listRowWidth }
        Instantiator {
            model: moveMenu.game.titleId !== undefined ? root.moveTargets(moveMenu.game) : []
            delegate: StyledMenuItem {
                required property var modelData
                text: root.placeText(modelData)
                iconName: modelData.drive === "usb" ? "usb" : "hard-drive"
                onTriggered: {
                    var game = moveMenu.game
                    moveMenu.close()
                    var body = qsTr("ShadowMountPlus copies %1 to %2, then deletes the original at %3. It can be "
                                    + "cancelled until it starts deleting. If the console turns off during the move, "
                                    + "check both places afterwards.").arg(game.name).arg(modelData.path).arg(game.path)
                    if (game.shares.length > 0)
                        body += "\n\n" + qsTr("These share its image and move with it: %1.").arg(game.shares.join(", "))
                    // The internal drive asks what an upload there asks.
                    var internal = modelData.drive === "internal"
                    moveConfirm.heading = qsTr("Move %1?").arg(game.name)
                    moveConfirm.body = body
                    moveConfirm.warning = internal ? root.corruptionWarning : ""
                    moveConfirm.checkText = internal ? qsTr("I have a backup and want the internal drive anyway") : ""
                    moveConfirm.payload = { titleId: game.titleId, destination: modelData.path }
                    moveConfirm.open()
                }
            }
            onObjectAdded: (index, object) => moveMenu.insertItem(index, object)
            onObjectRemoved: (index, object) => moveMenu.removeItem(object)
        }
    }
    FileDialog {
        id: filesDialog
        title: qsTr("Images or files to send")
        fileMode: FileDialog.OpenFiles
        nameFilters: [qsTr("Game images (*.ffpkg *.exfat *.ffpfs *.ffpfsc)"), qsTr("All files (*)")]
        onAccepted: {
            var list = root.picked.slice()
            for (var i = 0; i < selectedFiles.length; ++i)
                list.push(selectedFiles[i].toString())
            root.picked = list
        }
    }
    FolderDialog {
        id: folderDialog
        title: qsTr("A game folder to send")
        onAccepted: root.picked = root.picked.concat([selectedFolder.toString()])
    }

    // The page, straight on the sheet (in the main area the sheet is the
    // frame; over Remote Play the overlay is).
    ColumnLayout {
        anchors.fill: parent
        anchors.leftMargin: root.framed ? Theme.space6 : 0
        anchors.rightMargin: root.framed ? Theme.space6 : 0
        anchors.topMargin: root.framed ? Theme.space6 : 0
        anchors.bottomMargin: root.framed ? Theme.space3 : 0
        spacing: Theme.space4

        // Over Remote Play the overlay names the page: only the summary and the actions.
        PageHeader {
            title: root.framed ? qsTr("ShadowMountPlus") : ""
            rule: false
            // "Experimental" leads the summary.
            subtitle: qsTr("Experimental") + " · "
                      + (root.found ? qsTr("%1 · version %2").arg(shadowMount.consoleName).arg(shadowMount.version)
                                    : shadowMount.consoleName)
            // Not found: the state's own Ask again stands in for these.
            StyledButton {
                Layout.alignment: Qt.AlignVCenter
                visible: root.found
                iconName: "search"
                text: qsTr("Scan now")
                enabled: !shadowMount.busy
                ToolTip.visible: hovered
                ToolTip.text: qsTr("Ask ShadowMountPlus to look for games again, retrying what it gave up on")
                ToolTip.delay: Theme.tooltipDelay
                onClicked: shadowMount.scan()
            }
            StyledToolButton {
                Layout.alignment: Qt.AlignVCenter
                visible: root.found
                iconName: shadowMount.busy ? "loader" : "refresh"
                spinning: shadowMount.busy
                enabled: !shadowMount.busy
                ToolTip.visible: hovered
                ToolTip.text: qsTr("Ask ShadowMountPlus again")
                ToolTip.delay: Theme.tooltipDelay
                Accessible.name: ToolTip.text
                onClicked: shadowMount.refresh()
            }
        }

        // ── not (yet) talking to it: what stands, and what to do, in the page's place
        Item {
            visible: !root.found
            Layout.fillWidth: true
            Layout.fillHeight: true
            StateView {
                anchors.centerIn: parent
                width: Math.min(parent.width, Theme.stateViewWidth)
                kind: shadowMount.state === "checking" ? "loading"
                    : shadowMount.state === "not-ps5" ? "unsupported" : "offline"
                title: shadowMount.state === "checking" ? shadowMount.stateText : ""
                text: shadowMount.state === "checking" ? ""
                    : shadowMount.stateText.length > 0 ? shadowMount.stateText
                                                       : qsTr("ShadowMountPlus has not been asked yet.")
                StyledButton {
                    visible: shadowMount.state !== "not-ps5" && shadowMount.state !== "checking"
                    iconName: "refresh"
                    text: qsTr("Ask again")
                    primary: true
                    enabled: !shadowMount.busy
                    onClicked: shadowMount.refresh()
                }
                // Only where starting it is the way on (not a setting in its file).
                StyledButton {
                    visible: shadowMount.state === "silent" || shadowMount.state === "not-found"
                    iconName: "zap"
                    text: qsTr("Open Payloads")
                    onClicked: window.goTo("payloads")
                }
            }
        }

        // ── its API answers this PC: so does it any device on the network.
        // A standing condition, read with the page.
        Banner {
            objectName: "smpLanBanner"
            visible: root.found
            Layout.fillWidth: true
            Layout.minimumHeight: implicitHeight
            tone: "warn"
            text: qsTr("ShadowMountPlus's API answers any device on your network without a password, and web "
                       + "pages opened on those devices can use it too. It can move, uninstall and delete "
                       + "games. Use it only on a network you trust, and turn LAN access off in its settings "
                       + "when you don't need it.")
        }

        // ── a move: ours (followed by its id) or one started elsewhere
        Plate {
            visible: root.hasJob
            Layout.fillWidth: true
            implicitHeight: jobColumn.implicitHeight + 2 * padding
            ColumnLayout {
                id: jobColumn
                x: parent.padding
                y: parent.padding
                width: parent.width - 2 * parent.padding
                spacing: Theme.space2
                Text {
                    Layout.fillWidth: true
                    wrapMode: Text.WordWrap
                    textFormat: Text.PlainText
                    color: Theme.textPrimary
                    font: Theme.typeBodyStrong
                    text: root.job.ours ? qsTr("Moving %1 to %2").arg(root.job.name).arg(root.job.to)
                                        : root.elsewhereText(root.job)
                }
                Text {
                    Layout.fillWidth: true
                    wrapMode: Text.WordWrap
                    textFormat: Text.PlainText
                    color: Theme.textSecondary
                    font: Theme.typeCaption
                    text: root.job.stateText + (root.job.total > 0
                          ? "  ·  " + app.queue.bytesText(root.job.processed) + " / " + app.queue.bytesText(root.job.total)
                          : "") + (root.job.ours ? "" : "\n" + qsTr("Move and Uninstall wait for it to end."))
                }
                ProgressTrack {
                    Layout.fillWidth: true
                    value: Math.max(0, Math.min(1, (root.job.percent || 0) / 100))
                    valueText: root.job.percent > 0 ? Math.round(root.job.percent) + " %" : ""
                }
                Text {
                    visible: root.job.stalled === true || root.job.quiet === true
                    Layout.fillWidth: true
                    wrapMode: Text.WordWrap
                    Accessible.role: Accessible.AlertMessage
                    Accessible.name: text
                    color: Theme.warnText
                    font: Theme.typeCaption
                    text: root.job.stalled === true
                          ? qsTr("The console stopped answering during the move. This app keeps asking; it never "
                                 + "cancels or starts the move again on its own.")
                          : qsTr("ShadowMountPlus has reported no progress for a minute or more. This app keeps "
                                 + "asking; it never cancels or starts the move again on its own.")
                }
                // Cancelling needs an answering console, and ends once it deletes the original.
                StyledButton {
                    visible: root.job.ours === true && root.job.stalled !== true && root.job.deleting !== true
                    chip: true
                    enabled: root.job.cancellable === true && !shadowMount.busy
                    maximumWidth: jobColumn.width
                    text: qsTr("Cancel the move")
                    onClicked: shadowMount.cancelMove()
                }
                Text {
                    visible: root.job.ours === true && root.job.stalled !== true && root.job.deleting !== true
                             && root.job.cancellable !== true
                    Layout.fillWidth: true
                    wrapMode: Text.WordWrap
                    color: Theme.textSecondary
                    font: Theme.typeCaption
                    text: qsTr("It cannot be cancelled now.")
                }
            }
        }
        // How a move this app followed ended, until dismissed.
        Banner {
            objectName: "smpOutcome"
            visible: shadowMount.outcome.length > 0
            Layout.fillWidth: true
            Layout.minimumHeight: implicitHeight
            tone: shadowMount.outcomeError ? "warn" : "ok"
            text: shadowMount.outcome
            StyledButton {
                chip: true
                text: qsTr("Dismiss")
                onClicked: shadowMount.dismissOutcome()
            }
        }
        Text {
            visible: shadowMount.message.length > 0
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            textFormat: Text.PlainText
            text: shadowMount.message
            color: shadowMount.messageError ? Theme.warnText : Theme.textSecondary
            font: Theme.typeCaption
        }

        // ── its games | an upload | its settings; the hairline runs the page's width
        Item {
            visible: root.found
            Layout.fillWidth: true
            implicitHeight: tabs.implicitHeight
            ShelfTile.TabTrack {
                width: parent.width
                height: tabs.height
            }
            TabBar {
                id: tabs
                width: Math.min(implicitWidth, parent.width)
                currentIndex: root.tab
                onCurrentIndexChanged: root.tab = currentIndex
                spacing: 0
                background: null
                Keys.onLeftPressed: if (currentIndex > 0) --currentIndex
                Keys.onRightPressed: if (currentIndex < count - 1) ++currentIndex
                StyledTab { width: implicitWidth; text: qsTr("Games (%1)").arg(shadowMount.games.length) }
                StyledTab { width: implicitWidth; text: qsTr("Upload") }
                StyledTab { width: implicitWidth; text: qsTr("Settings") }
            }
        }

        StackLayout {
            visible: root.found
            Layout.fillWidth: true
            Layout.fillHeight: true
            currentIndex: root.tab

            // ── Games: list rows on one card, as tall as they need up to the page's foot
            Item {
                StateView {
                    visible: shadowMount.games.length === 0
                    anchors.centerIn: parent
                    width: Math.min(parent.width, Theme.stateViewWidth)
                    kind: "empty"
                    iconName: "hard-drive"
                    text: qsTr("ShadowMountPlus lists no games yet. Send a game on the Upload tab, or put one where it "
                               + "looks (Settings tab) and press Scan now.")
                }
                Plate {
                    visible: shadowMount.games.length > 0
                    width: parent.width
                    height: Math.min(parent.height, gameList.contentHeight + 2 * Theme.space1)
                    ListView {
                        id: gameList
                        // The rows' words on the cards' 16 px column, their buttons 16 px from the edge.
                        anchors.fill: parent
                        anchors.topMargin: Theme.space1
                        anchors.bottomMargin: Theme.space1
                        anchors.leftMargin: Theme.cardPadding - Theme.rowPadding
                        anchors.rightMargin: Theme.cardPadding - Theme.space2
                        clip: true
                        boundsBehavior: Flickable.StopAtBounds
                        model: shadowMount.games
                        ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
                        delegate: Item {
                            id: game
                            required property var modelData
                            required property int index
                            width: gameList.width
                            height: extras.y + extras.height
                            // The row that has the keyboard stays in sight.
                            function follow(focused) { if (focused) gameList.positionViewAtIndex(game.index, ListView.Contain) }
                            // An installed package has nothing to mount: no button, no reason.
                            readonly property var reasons: {
                                var out = []
                                var mountWhy = modelData.mounted ? modelData.unmountWhy : modelData.mountWhy
                                if (mountWhy.length > 0 && !modelData.installedPkg)
                                    out.push((modelData.mounted ? qsTr("Can't unmount: %1") : qsTr("Can't mount: %1"))
                                             .arg(mountWhy))
                                if (modelData.moveWhy.length > 0)
                                    out.push(qsTr("Can't move: %1").arg(modelData.moveWhy))
                                if (modelData.uninstallWhy.length > 0)
                                    out.push(qsTr("Can't uninstall: %1").arg(modelData.uninstallWhy))
                                return out
                            }

                            EngravedRule {
                                visible: game.index > 0
                                x: Theme.rowPadding
                                width: parent.width - Theme.rowPadding - Theme.space2
                            }
                            ListRow {
                                id: gameRow
                                // Its buttons are the row's actions: the row itself is not a stop.
                                interactive: false
                                activeFocusOnTab: false
                                title: game.modelData.name
                                titleObjectName: "smpGameName"
                                meta: [game.modelData.titleId, game.modelData.version, game.modelData.platform,
                                       root.sourceName(game.modelData.sourceType), root.driveName(game.modelData.drive),
                                       game.modelData.installedPkg ? "" : game.modelData.mounted ? qsTr("mounted")
                                                                                                : qsTr("not mounted")]
                                      .filter(function (part) { return part.length > 0 }).join("  ·  ")
                                width: parent.width - gameActions.width - Theme.space3
                            }
                            // The row's actions, centred on the whole row (title, meta and the lines under them).
                            RowLayout {
                                id: gameActions
                                anchors.right: parent.right
                                anchors.rightMargin: Theme.space2
                                y: Math.round((game.height - height) / 2)
                                spacing: Theme.space2
                                StyledButton {
                                    objectName: "smpMountButton"
                                    visible: !game.modelData.installedPkg
                                    chip: true
                                    text: game.modelData.mounted ? qsTr("Unmount") : qsTr("Mount")
                                    enabled: !shadowMount.busy && (game.modelData.mounted ? game.modelData.unmountWhy
                                                                                          : game.modelData.mountWhy).length === 0
                                    onActiveFocusChanged: game.follow(activeFocus)
                                    onClicked: {
                                        if (game.modelData.mounted)
                                            return shadowMount.unmount(game.modelData.titleId)
                                        if (shadowMount.mountWarned)
                                            return shadowMount.mount(game.modelData.titleId, true)
                                        mountConfirm.heading = qsTr("Mount %1?").arg(game.modelData.name)
                                        mountConfirm.body = qsTr("ShadowMountPlus mounts %1 from %2. This is asked once "
                                                                 + "each time the app runs.")
                                                            .arg(game.modelData.name).arg(game.modelData.path)
                                        mountConfirm.payload = { titleId: game.modelData.titleId }
                                        mountConfirm.open()
                                    }
                                }
                                StyledButton {
                                    id: moveButton
                                    objectName: "smpMoveButton"
                                    chip: true
                                    text: qsTr("Move…")
                                    enabled: !shadowMount.busy && game.modelData.moveWhy.length === 0
                                             && root.moveTargets(game.modelData).length > 0
                                    onActiveFocusChanged: game.follow(activeFocus)
                                    onClicked: {
                                        // The question opens from a menu item: the keyboard comes back here.
                                        moveConfirm.opener = moveButton
                                        moveMenu.game = game.modelData
                                        moveMenu.popup(moveButton, 0, moveButton.height + Theme.space1)
                                    }
                                }
                                StyledButton {
                                    objectName: "smpUninstallButton"
                                    chip: true
                                    danger: true
                                    text: qsTr("Uninstall…")
                                    enabled: !shadowMount.busy && game.modelData.uninstallWhy.length === 0
                                    onActiveFocusChanged: game.follow(activeFocus)
                                    onClicked: {
                                        var g = game.modelData
                                        uninstallConfirm.heading = qsTr("Uninstall %1?").arg(g.name)
                                        uninstallConfirm.body = g.installedPkg
                                            ? qsTr("%1 (%2) is an installed package. The console deletes the installed "
                                                   + "game; to play it again, install its package again.")
                                              .arg(g.name).arg(g.titleId)
                                            : qsTr("%1 (%2) leaves the home screen. Its folder or image stays at %3, so "
                                                   + "ShadowMountPlus may add it back at its next scan unless you remove "
                                                   + "it from there. Its saved data stays on the console.")
                                              .arg(g.name).arg(g.titleId).arg(g.path)
                                        uninstallConfirm.payload = { titleId: g.titleId }
                                        uninstallConfirm.open()
                                    }
                                }
                            }
                            // Where it is, and why an action is off, in words a
                            // keyboard can reach: under the title, on its column.
                            Column {
                                id: extras
                                // The row's title and meta sit this far in from its top: these
                                // lines follow the meta as it follows the title, and end as far
                                // from the next row.
                                readonly property int inset: Math.round((gameRow.height - Theme.lineBody - Theme.lineCaption) / 2)
                                x: Theme.rowPadding
                                y: gameRow.height - inset
                                width: gameRow.width - Theme.rowPadding - Theme.space2
                                bottomPadding: inset
                                spacing: Theme.space1
                                ElideText {
                                    width: parent.width
                                    elide: Text.ElideMiddle
                                    textFormat: Text.PlainText
                                    color: Theme.textSecondary
                                    font: Theme.typeMonoSmall
                                    text: game.modelData.path
                                }
                                Text {
                                    visible: game.reasons.length > 0
                                    width: parent.width
                                    wrapMode: Text.WordWrap
                                    textFormat: Text.PlainText
                                    color: Theme.textSecondary
                                    font: Theme.typeCaption
                                    text: game.reasons.join("\n")
                                }
                            }
                        }
                    }
                }
            }

            // ── Upload: through the transfers queue
            Flickable {
                contentWidth: width
                contentHeight: uploadColumn.implicitHeight
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
                ColumnLayout {
                    id: uploadColumn
                    width: parent.width
                    spacing: Theme.space3
                    // The authors' warning, what, then where and Send: one card, its
                    // groups under their labels.
                    Plate {
                        Layout.fillWidth: true
                        implicitHeight: uploadCard.implicitHeight + 2 * padding
                        ColumnLayout {
                            id: uploadCard
                            x: parent.padding
                            y: parent.padding
                            width: parent.width - 2 * parent.padding
                            spacing: Theme.space3
                            Banner {
                                Layout.fillWidth: true
                                Layout.minimumHeight: implicitHeight
                                tone: "warn"
                                text: root.corruptionWarning
                            }
                            Eyebrow { text: qsTr("What to send") }
                            Flow {
                                Layout.fillWidth: true
                                spacing: Theme.space2
                                StyledButton {
                                    iconName: "file"
                                    text: qsTr("Choose files…")
                                    maximumWidth: uploadCard.width
                                    onClicked: filesDialog.open()
                                }
                                StyledButton {
                                    iconName: "folder"
                                    text: qsTr("Choose a folder…")
                                    maximumWidth: uploadCard.width
                                    onClicked: folderDialog.open()
                                }
                                StyledButton {
                                    visible: root.picked.length > 0
                                    subtle: true
                                    text: qsTr("Clear")
                                    maximumWidth: uploadCard.width
                                    onClicked: root.picked = []
                                }
                            }
                            Text {
                                Layout.fillWidth: true
                                wrapMode: Text.WrapAnywhere
                                textFormat: Text.PlainText
                                color: root.picked.length === 0 ? Theme.textSecondary : Theme.textPrimary
                                font: root.picked.length === 0 ? Theme.typeCaption : Theme.typeMonoSmall
                                text: root.picked.length === 0 ? qsTr("Nothing chosen yet.")
                                      : root.picked.map(function (url) { return root.fileName(url) }).join("\n")
                            }
                            EngravedRule { Layout.fillWidth: true }
                            Eyebrow { text: qsTr("Send to") }
                            Text {
                                visible: shadowMount.destinations.length === 0
                                Layout.fillWidth: true
                                wrapMode: Text.WordWrap
                                color: Theme.textSecondary
                                font: Theme.typeCaption
                                text: qsTr("ShadowMountPlus lists no drive to send to.")
                            }
                            // Where, and Send beside it; while it cannot send, why, under them.
                            RowLayout {
                                // As wide as its parts (a layout in a layout fills by default).
                                Layout.fillWidth: false
                                Layout.maximumWidth: uploadCard.width
                                spacing: Theme.space2
                                StyledCombo {
                                    id: driveBox
                                    objectName: "smpDriveBox"
                                    visible: shadowMount.destinations.length > 0
                                    // Narrower only when the card is.
                                    Layout.fillWidth: true
                                    Layout.preferredWidth: Theme.listRowWidth + Theme.space10 * 2
                                    Layout.minimumWidth: Theme.fieldNameWidth
                                    readonly property var places: root.sortedDestinations()
                                    model: places.map(function (place) { return root.placeText(place) })
                                    currentIndex: -1
                                    displayText: currentIndex < 0 ? qsTr("Choose a drive") : currentText
                                    Accessible.name: qsTr("Send to")
                                    onActivated: function (index) { root.destination = places[index].path }
                                    // ComboBox sets currentIndex to 0 after a model change: the
                                    // person's choice is put back after that (or none).
                                    onModelChanged: {
                                        currentIndex = places.findIndex(function (place) { return place.path === root.destination })
                                        if (currentIndex < 0)
                                            root.destination = ""
                                    }
                                }
                                StyledButton {
                                    id: sendButton
                                    primary: true
                                    iconName: "upload"
                                    text: qsTr("Send")
                                    enabled: root.picked.length > 0 && root.destination.length > 0
                                             && root.check.problem.length === 0
                                    onClicked: root.send()
                                }
                            }
                            Text {
                                visible: !(root.picked.length > 0 && root.destination.length > 0)
                                Layout.fillWidth: true
                                wrapMode: Text.WordWrap
                                color: Theme.textSecondary
                                font: Theme.typeCaption
                                text: qsTr("Choose what to send and a drive first.")
                            }
                            Banner {
                                visible: root.check.problem.length > 0
                                Layout.fillWidth: true
                                Layout.minimumHeight: implicitHeight
                                tone: "error"
                                text: root.check.problem
                            }
                            EngravedRule { Layout.fillWidth: true }
                            // What uploads stopped for good left in staging: listed, deleted when asked.
                            Eyebrow { text: qsTr("Unfinished uploads") }
                            Text {
                                readonly property bool listed: shadowMount.leftoversLooked && shadowMount.leftovers.length > 0
                                Layout.fillWidth: true
                                wrapMode: listed ? Text.WrapAnywhere : Text.WordWrap
                                textFormat: Text.PlainText
                                color: listed ? Theme.textPrimary : Theme.textSecondary
                                font: listed ? Theme.typeMonoSmall : Theme.typeCaption
                                text: !shadowMount.leftoversLooked
                                      ? qsTr("An image whose upload stopped and was taken off the transfers panel leaves its "
                                             + "piece (.orbislink-part) in orbislink/staging on its drive.")
                                      : shadowMount.leftovers.length === 0 ? qsTr("None found.")
                                      : shadowMount.leftovers.map(function (item) {
                                            return item.path + "  ·  " + app.queue.bytesText(item.size) }).join("\n")
                            }
                            Flow {
                                Layout.fillWidth: true
                                spacing: Theme.space2
                                StyledButton {
                                    objectName: "smpLeftoversFind"
                                    chip: true
                                    iconName: "search"
                                    text: qsTr("Look for them")
                                    maximumWidth: uploadCard.width
                                    enabled: !shadowMount.busy && app.canUseFtp
                                    onClicked: shadowMount.findLeftovers()
                                }
                                StyledButton {
                                    objectName: "smpLeftoversDelete"
                                    visible: shadowMount.leftovers.length > 0
                                    chip: true
                                    danger: true
                                    text: qsTr("Delete…")
                                    maximumWidth: uploadCard.width
                                    enabled: !shadowMount.busy
                                    onClicked: {
                                        leftoversConfirm.heading = qsTr("Delete %n unfinished upload(s)?", "",
                                                                        shadowMount.leftovers.length)
                                        leftoversConfirm.body = qsTr("Only the pieces listed are deleted. An upload from "
                                                                     + "another PC still under way to this console is listed "
                                                                     + "too: delete only while nothing is being sent to it.")
                                        leftoversConfirm.open()
                                    }
                                }
                            }
                        }
                    }
                    // How it goes, under the card as on the Settings tab.
                    Text {
                        Layout.fillWidth: true
                        wrapMode: Text.WordWrap
                        color: Theme.textSecondary
                        font: Theme.typeCaption
                        text: qsTr("Files go over FTP in the transfers panel. An image is renamed into place only once "
                                   + "it is whole, then ShadowMountPlus is asked to scan for it.")
                    }
                }
            }

            // ── Settings, read only: label and value rows on one card, as Settings shows its own
            Flickable {
                contentWidth: width
                contentHeight: settingsColumn.implicitHeight
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
                ColumnLayout {
                    id: settingsColumn
                    width: parent.width
                    spacing: Theme.space3
                    Text {
                        visible: !shadowMount.settings.read
                        Layout.fillWidth: true
                        wrapMode: Text.WordWrap
                        color: Theme.textPrimary
                        font: Theme.typeBody
                        text: qsTr("Its settings could not be read.")
                    }
                    Plate {
                        visible: shadowMount.settings.read === true
                        Layout.fillWidth: true
                        implicitHeight: factColumn.implicitHeight
                        Column {
                            id: factColumn
                            x: parent.padding
                            width: parent.width - 2 * parent.padding
                            // The labels' column: as wide as the longest label, up to a third of the card.
                            readonly property real labelWidth: {
                                var most = 0
                                for (var i = 0; i < facts.count; ++i)
                                    if (facts.itemAt(i))
                                        most = Math.max(most, facts.itemAt(i).labelNeed)
                                return Math.ceil(Math.min(most, width / 3))
                            }
                            // A one-line fact is a 40 px row; a longer one keeps the same margins.
                            readonly property int pad: Math.round((Theme.rowHeight - Theme.lineBody) / 2)
                            Repeater {
                                id: facts
                                model: !shadowMount.settings.read ? [] : [
                                    [qsTr("API"), shadowMount.settings.apiEnabled ? qsTr("on") : qsTr("off")],
                                    [qsTr("Port"), String(shadowMount.port)],
                                    [qsTr("LAN access"), shadowMount.settings.lanAccess ? qsTr("on") : qsTr("off")],
                                    [qsTr("Remove missing games"), !shadowMount.settings.autoRemove ? qsTr("off")
                                        : shadowMount.settings.autoRemoveDelay >= 60 && shadowMount.settings.autoRemoveDelay % 60 === 0
                                        ? qsTr("on, after %n minute(s)", "", shadowMount.settings.autoRemoveDelay / 60)
                                        : qsTr("on, after %n second(s)", "", shadowMount.settings.autoRemoveDelay)],
                                    [qsTr("Where it looks"), shadowMount.settings.scanPaths.length > 0
                                        ? shadowMount.settings.scanPaths.join("\n") : qsTr("its built-in folders")]
                                ]
                                delegate: Item {
                                    id: fact
                                    required property var modelData
                                    required property int index
                                    readonly property real labelNeed: label.implicitWidth
                                    width: factColumn.width
                                    height: Math.max(label.implicitHeight, value.implicitHeight) + 2 * factColumn.pad
                                    Text {
                                        id: label
                                        y: factColumn.pad
                                        width: factColumn.labelWidth
                                        wrapMode: Text.WordWrap
                                        textFormat: Text.PlainText
                                        text: fact.modelData[0]
                                        color: Theme.textSecondary
                                        font: Theme.typeBody
                                        lineHeightMode: Text.FixedHeight
                                        lineHeight: Theme.lineBody
                                    }
                                    Text {
                                        id: value
                                        x: factColumn.labelWidth + Theme.space4
                                        y: factColumn.pad
                                        width: parent.width - x
                                        wrapMode: Text.WordWrap
                                        textFormat: Text.PlainText
                                        text: fact.modelData[1]
                                        color: Theme.textPrimary
                                        font: Theme.typeBody
                                        lineHeightMode: Text.FixedHeight
                                        lineHeight: Theme.lineBody
                                    }
                                    EngravedRule {
                                        visible: fact.index < facts.count - 1
                                        anchors.bottom: parent.bottom
                                        width: parent.width
                                    }
                                }
                            }
                        }
                    }
                    Text {
                        Layout.fillWidth: true
                        wrapMode: Text.WordWrap
                        color: Theme.textSecondary
                        font: Theme.typeCaption
                        text: qsTr("Read only: change them on the console. Its network share settings are not read by this app.")
                    }
                }
            }
        }
    }
}
