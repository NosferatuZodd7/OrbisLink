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
    readonly property color warnInk: Theme.light ? Qt.darker(Theme.warn, 1.3) : Theme.warn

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
        topPadding: 8
        bottomPadding: 8
        background: ShelfTile.MenuGlass { implicitWidth: 360 }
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

    ColumnLayout {
        anchors.fill: parent
        anchors.leftMargin: root.framed ? Theme.gutter : 18
        anchors.rightMargin: root.framed ? Theme.gutter : 18
        anchors.topMargin: root.framed ? 22 : 18
        anchors.bottomMargin: root.framed ? 12 : 14
        spacing: 14

        PageHeader {
            id: pageHeader
            visible: root.framed
            eyebrow: qsTr("Console tools · Experimental")
            title: qsTr("ShadowMountPlus")
            iconName: "hard-drive"
            subtitle: root.found ? qsTr("%1 · version %2").arg(shadowMount.consoleName).arg(shadowMount.version)
                                 : shadowMount.consoleName
            Item {
                id: headerSlot
                implicitWidth: childrenRect.width
                implicitHeight: childrenRect.height
            }
        }
        RowLayout {
            visible: !root.framed
            Layout.fillWidth: true
            spacing: 12
            Text {
                Layout.fillWidth: true
                elide: Text.ElideRight
                textFormat: Text.PlainText
                text: qsTr("Experimental") + "  ·  " + pageHeader.subtitle
                color: Theme.textSecondary
                font.pixelSize: 12
            }
            Item {
                id: overlaySlot
                implicitWidth: childrenRect.width
                implicitHeight: childrenRect.height
            }
        }
        // Not found: the state's own Ask again stands in for these.
        Row {
            visible: root.found
            parent: root.framed ? headerSlot : overlaySlot
            spacing: 8
            StyledButton {
                anchors.verticalCenter: parent.verticalCenter
                iconName: "search"
                text: qsTr("Scan now")
                visible: root.found
                enabled: !shadowMount.busy
                ToolTip.visible: hovered
                ToolTip.text: qsTr("Ask ShadowMountPlus to look for games again, retrying what it gave up on")
                onClicked: shadowMount.scan()
            }
            StyledToolButton {
                anchors.verticalCenter: parent.verticalCenter
                iconName: shadowMount.busy ? "loader" : "refresh"
                spinning: shadowMount.busy
                enabled: !shadowMount.busy
                ToolTip.visible: hovered
                ToolTip.text: qsTr("Ask ShadowMountPlus again")
                Accessible.name: ToolTip.text
                onClicked: shadowMount.refresh()
            }
        }

        // ── not (yet) talking to it: what stands, and what to do
        Plate {
            visible: !root.found
            Layout.fillWidth: true
            radius: 16
            implicitHeight: stateColumn.implicitHeight + 32
            ColumnLayout {
                id: stateColumn
                anchors.fill: parent
                anchors.margins: 16
                spacing: 10
                Text {
                    objectName: "smpStateText"
                    Layout.fillWidth: true
                    wrapMode: Text.WordWrap
                    textFormat: Text.PlainText
                    color: Theme.text
                    font.pixelSize: 13
                    text: shadowMount.stateText.length > 0 ? shadowMount.stateText
                                                           : qsTr("ShadowMountPlus has not been asked yet.")
                }
                RowLayout {
                    spacing: 8
                    visible: shadowMount.state !== "not-ps5" && shadowMount.state !== "checking"
                    StyledButton {
                        iconName: "refresh"
                        text: qsTr("Ask again")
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
        }

        // ── its API answers this PC: so does it any device on the network
        Plate {
            visible: root.found
            Layout.fillWidth: true
            radius: 14
            color: Theme.alpha(Theme.warn, Theme.light ? 0.12 : 0.10)
            border.color: Theme.alpha(Theme.warn, 0.40)
            implicitHeight: lanRow.implicitHeight + 20
            RowLayout {
                id: lanRow
                anchors.fill: parent
                anchors.margins: 10
                anchors.leftMargin: 14
                spacing: 10
                Icon {
                    Layout.alignment: Qt.AlignTop
                    name: "warning"
                    size: 16
                    color: root.warnInk
                }
                // A standing condition, read with the page: not an alert.
                Text {
                    objectName: "smpLanBanner"
                    Layout.fillWidth: true
                    wrapMode: Text.WordWrap
                    textFormat: Text.PlainText
                    text: qsTr("ShadowMountPlus's API answers any device on your network without a password, and web "
                               + "pages opened on those devices can use it too. It can move, uninstall and delete "
                               + "games. Use it only on a network you trust, and turn LAN access off in its settings "
                               + "when you don't need it.")
                    color: Theme.text
                    font.pixelSize: Theme.fontSmall
                }
            }
        }

        // ── a move: ours (followed by its id) or one started elsewhere
        Plate {
            visible: root.hasJob
            Layout.fillWidth: true
            radius: 16
            implicitHeight: jobColumn.implicitHeight + 28
            ColumnLayout {
                id: jobColumn
                anchors.fill: parent
                anchors.margins: 14
                spacing: 6
                Text {
                    Layout.fillWidth: true
                    wrapMode: Text.WordWrap
                    textFormat: Text.PlainText
                    color: Theme.ink
                    font.pixelSize: 13
                    font.weight: Font.DemiBold
                    text: root.job.ours ? qsTr("Moving %1 to %2").arg(root.job.name).arg(root.job.to)
                                        : root.elsewhereText(root.job)
                }
                Text {
                    Layout.fillWidth: true
                    wrapMode: Text.WordWrap
                    textFormat: Text.PlainText
                    color: Theme.textSecondary
                    font.pixelSize: Theme.fontSmall
                    text: root.job.stateText + (root.job.total > 0
                          ? "  ·  " + app.queue.bytesText(root.job.processed) + " / " + app.queue.bytesText(root.job.total)
                          : "") + (root.job.percent > 0 ? "  ·  " + Math.round(root.job.percent) + "%" : "")
                          + (root.job.ours ? "" : "\n" + qsTr("Move and Uninstall wait for it to end."))
                }
                Rectangle {
                    Layout.fillWidth: true
                    implicitHeight: 4
                    radius: 2
                    color: Theme.controlFill
                    Rectangle {
                        width: parent.width * Math.max(0, Math.min(1, (root.job.percent || 0) / 100))
                        height: parent.height
                        radius: 2
                        color: Theme.accent
                    }
                }
                Text {
                    visible: root.job.stalled === true || root.job.quiet === true
                    Layout.fillWidth: true
                    wrapMode: Text.WordWrap
                    Accessible.role: Accessible.AlertMessage
                    Accessible.name: text
                    color: root.warnInk
                    font.pixelSize: Theme.fontSmall
                    text: root.job.stalled === true
                          ? qsTr("The console stopped answering during the move. This app keeps asking; it never "
                                 + "cancels or starts the move again on its own.")
                          : qsTr("ShadowMountPlus has reported no progress for a minute or more. This app keeps "
                                 + "asking; it never cancels or starts the move again on its own.")
                }
                // Cancelling needs an answering console, and ends once it deletes the original.
                StyledButton {
                    visible: root.job.ours === true && root.job.stalled !== true && root.job.deleting !== true
                    enabled: root.job.cancellable === true && !shadowMount.busy
                    text: qsTr("Cancel the move")
                    onClicked: shadowMount.cancelMove()
                }
                Text {
                    visible: root.job.ours === true && root.job.stalled !== true && root.job.deleting !== true
                             && root.job.cancellable !== true
                    Layout.fillWidth: true
                    wrapMode: Text.WordWrap
                    color: Theme.textSecondary
                    font.pixelSize: 11
                    text: qsTr("It cannot be cancelled now.")
                }
            }
        }
        // How a move this app followed ended, until dismissed.
        Plate {
            visible: shadowMount.outcome.length > 0
            Layout.fillWidth: true
            radius: 14
            color: shadowMount.outcomeError ? Theme.alpha(Theme.warn, Theme.light ? 0.12 : 0.10) : Theme.controlFill
            border.color: shadowMount.outcomeError ? Theme.alpha(Theme.warn, 0.40) : Theme.glassEdge
            implicitHeight: outcomeRow.implicitHeight + 20
            RowLayout {
                id: outcomeRow
                anchors.fill: parent
                anchors.margins: 10
                anchors.leftMargin: 14
                spacing: 10
                Text {
                    objectName: "smpOutcome"
                    Layout.fillWidth: true
                    wrapMode: Text.WordWrap
                    textFormat: Text.PlainText
                    Accessible.role: Accessible.AlertMessage
                    Accessible.name: text
                    text: shadowMount.outcome
                    color: Theme.text
                    font.pixelSize: Theme.fontSmall
                }
                StyledButton {
                    Layout.alignment: Qt.AlignVCenter
                    chip: true
                    text: qsTr("Dismiss")
                    onClicked: shadowMount.dismissOutcome()
                }
            }
        }
        Text {
            visible: shadowMount.message.length > 0
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            textFormat: Text.PlainText
            text: shadowMount.message
            color: shadowMount.messageError ? root.warnInk : Theme.textSecondary
            font.pixelSize: Theme.fontSmall
        }

        TabBar {
            id: tabs
            visible: root.found
            currentIndex: root.tab
            onCurrentIndexChanged: root.tab = currentIndex
            padding: 3
            spacing: 2
            background: ShelfTile.TabTrack {}
            Keys.onLeftPressed: if (currentIndex > 0) --currentIndex
            Keys.onRightPressed: if (currentIndex < count - 1) ++currentIndex
            StyledTab { width: implicitWidth; leftPadding: 14; rightPadding: 14; text: qsTr("Games (%1)").arg(shadowMount.games.length) }
            StyledTab { width: implicitWidth; leftPadding: 14; rightPadding: 14; text: qsTr("Upload") }
            StyledTab { width: implicitWidth; leftPadding: 14; rightPadding: 14; text: qsTr("Settings") }
        }

        StackLayout {
            visible: root.found
            Layout.fillWidth: true
            Layout.fillHeight: true
            currentIndex: root.tab

            // ── Games
            ColumnLayout {
                spacing: 8
                Text {
                    visible: shadowMount.games.length === 0
                    Layout.fillWidth: true
                    wrapMode: Text.WordWrap
                    color: Theme.textSecondary
                    font.pixelSize: 13
                    text: qsTr("ShadowMountPlus lists no games yet. Send a game on the Upload tab, or put one where it "
                               + "looks (Settings tab) and press Scan now.")
                }
                ListView {
                    id: gameList
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    clip: true
                    spacing: 8
                    boundsBehavior: Flickable.StopAtBounds
                    model: shadowMount.games
                    ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
                    delegate: Plate {
                        id: row
                        required property var modelData
                        required property int index
                        width: gameList.width - 14
                        radius: 14
                        implicitHeight: rowColumn.implicitHeight + 24
                        // The row that has the keyboard stays in sight.
                        function follow(focused) { if (focused) gameList.positionViewAtIndex(row.index, ListView.Contain) }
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
                        ColumnLayout {
                            id: rowColumn
                            anchors.fill: parent
                            anchors.margins: 12
                            spacing: 4
                            Text {
                                objectName: "smpGameName"
                                Layout.fillWidth: true
                                elide: Text.ElideRight
                                textFormat: Text.PlainText
                                text: row.modelData.name
                                color: Theme.ink
                                font.pixelSize: 14
                                font.weight: Font.DemiBold
                            }
                            Text {
                                Layout.fillWidth: true
                                wrapMode: Text.WordWrap
                                textFormat: Text.PlainText
                                color: Theme.textSecondary
                                font.pixelSize: Theme.fontSmall
                                text: [row.modelData.titleId, row.modelData.version, row.modelData.platform,
                                       root.sourceName(row.modelData.sourceType), root.driveName(row.modelData.drive),
                                       row.modelData.installedPkg ? "" : row.modelData.mounted ? qsTr("mounted")
                                                                                              : qsTr("not mounted")]
                                      .filter(function (part) { return part.length > 0 }).join("  ·  ")
                            }
                            Text {
                                Layout.fillWidth: true
                                elide: Text.ElideMiddle
                                textFormat: Text.PlainText
                                color: Theme.textSecondary
                                font.pixelSize: 11
                                text: row.modelData.path
                            }
                            RowLayout {
                                spacing: 8
                                Layout.topMargin: 4
                                StyledButton {
                                    objectName: "smpMountButton"
                                    visible: !row.modelData.installedPkg
                                    chip: true
                                    text: row.modelData.mounted ? qsTr("Unmount") : qsTr("Mount")
                                    enabled: !shadowMount.busy && (row.modelData.mounted ? row.modelData.unmountWhy
                                                                                         : row.modelData.mountWhy).length === 0
                                    onActiveFocusChanged: row.follow(activeFocus)
                                    onClicked: {
                                        if (row.modelData.mounted)
                                            return shadowMount.unmount(row.modelData.titleId)
                                        if (shadowMount.mountWarned)
                                            return shadowMount.mount(row.modelData.titleId, true)
                                        mountConfirm.heading = qsTr("Mount %1?").arg(row.modelData.name)
                                        mountConfirm.body = qsTr("ShadowMountPlus mounts %1 from %2. This is asked once "
                                                                 + "each time the app runs.")
                                                            .arg(row.modelData.name).arg(row.modelData.path)
                                        mountConfirm.payload = { titleId: row.modelData.titleId }
                                        mountConfirm.open()
                                    }
                                }
                                StyledButton {
                                    id: moveButton
                                    objectName: "smpMoveButton"
                                    chip: true
                                    text: qsTr("Move…")
                                    enabled: !shadowMount.busy && row.modelData.moveWhy.length === 0
                                             && root.moveTargets(row.modelData).length > 0
                                    onActiveFocusChanged: row.follow(activeFocus)
                                    onClicked: {
                                        // The question opens from a menu item: the keyboard comes back here.
                                        moveConfirm.opener = moveButton
                                        moveMenu.game = row.modelData
                                        moveMenu.popup(moveButton, 0, moveButton.height + 4)
                                    }
                                }
                                StyledButton {
                                    objectName: "smpUninstallButton"
                                    chip: true
                                    danger: true
                                    text: qsTr("Uninstall…")
                                    enabled: !shadowMount.busy && row.modelData.uninstallWhy.length === 0
                                    onActiveFocusChanged: row.follow(activeFocus)
                                    onClicked: {
                                        var g = row.modelData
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
                            // Why an action is off, in words a keyboard can reach.
                            Text {
                                visible: row.reasons.length > 0
                                Layout.fillWidth: true
                                wrapMode: Text.WordWrap
                                textFormat: Text.PlainText
                                color: Theme.textSecondary
                                font.pixelSize: 11
                                text: row.reasons.join("\n")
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
                    width: parent.width - 14
                    spacing: 10
                    Text {
                        Layout.fillWidth: true
                        wrapMode: Text.WordWrap
                        color: Theme.textSecondary
                        font.pixelSize: Theme.fontSmall
                        text: qsTr("Files go over FTP in the transfers panel. An image is renamed into place only once "
                                   + "it is whole, then ShadowMountPlus is asked to scan for it.")
                    }
                    RowLayout {
                        spacing: 8
                        StyledButton { iconName: "file"; text: qsTr("Choose files…"); onClicked: filesDialog.open() }
                        StyledButton { iconName: "folder"; text: qsTr("Choose a folder…"); onClicked: folderDialog.open() }
                        StyledButton {
                            visible: root.picked.length > 0
                            chip: true
                            text: qsTr("Clear")
                            onClicked: root.picked = []
                        }
                    }
                    Text {
                        Layout.fillWidth: true
                        wrapMode: Text.WordWrap
                        textFormat: Text.PlainText
                        color: Theme.text
                        font.pixelSize: Theme.fontSmall
                        text: root.picked.length === 0 ? qsTr("Nothing chosen yet.")
                              : root.picked.map(function (url) { return root.fileName(url) }).join("\n")
                    }
                    Eyebrow { text: qsTr("Send to") }
                    Text {
                        visible: shadowMount.destinations.length === 0
                        Layout.fillWidth: true
                        wrapMode: Text.WordWrap
                        color: Theme.textSecondary
                        font.pixelSize: Theme.fontSmall
                        text: qsTr("ShadowMountPlus lists no drive to send to.")
                    }
                    StyledCombo {
                        id: driveBox
                        objectName: "smpDriveBox"
                        visible: shadowMount.destinations.length > 0
                        Layout.preferredWidth: 460
                        Layout.maximumWidth: uploadColumn.width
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
                    Text {
                        Layout.fillWidth: true
                        wrapMode: Text.WordWrap
                        text: root.corruptionWarning
                        color: root.warnInk
                        font.pixelSize: Theme.fontSmall
                    }
                    Text {
                        visible: root.check.problem.length > 0
                        Layout.fillWidth: true
                        wrapMode: Text.WordWrap
                        textFormat: Text.PlainText
                        Accessible.role: Accessible.AlertMessage
                        Accessible.name: text
                        color: Theme.light ? Qt.darker(Theme.error, 1.3) : Theme.error
                        font.pixelSize: Theme.fontSmall
                        text: root.check.problem
                    }
                    StyledButton {
                        primary: true
                        iconName: "upload"
                        text: qsTr("Send")
                        enabled: root.picked.length > 0 && root.destination.length > 0 && root.check.problem.length === 0
                        onClicked: root.send()
                    }
                    Text {
                        visible: !(root.picked.length > 0 && root.destination.length > 0)
                        Layout.fillWidth: true
                        wrapMode: Text.WordWrap
                        color: Theme.textSecondary
                        font.pixelSize: 11
                        text: qsTr("Choose what to send and a drive first.")
                    }
                    // What uploads stopped for good left in staging: listed, deleted when asked.
                    Eyebrow { text: qsTr("Unfinished uploads") }
                    Text {
                        Layout.fillWidth: true
                        wrapMode: Text.WordWrap
                        textFormat: Text.PlainText
                        color: Theme.textSecondary
                        font.pixelSize: Theme.fontSmall
                        text: !shadowMount.leftoversLooked
                              ? qsTr("An image whose upload stopped and was taken off the transfers panel leaves its "
                                     + "piece (.orbislink-part) in orbislink/staging on its drive.")
                              : shadowMount.leftovers.length === 0 ? qsTr("None found.")
                              : shadowMount.leftovers.map(function (item) {
                                    return item.path + "  ·  " + app.queue.bytesText(item.size) }).join("\n")
                    }
                    RowLayout {
                        spacing: 8
                        StyledButton {
                            objectName: "smpLeftoversFind"
                            chip: true
                            iconName: "search"
                            text: qsTr("Look for them")
                            enabled: !shadowMount.busy && app.canUseFtp
                            onClicked: shadowMount.findLeftovers()
                        }
                        StyledButton {
                            objectName: "smpLeftoversDelete"
                            visible: shadowMount.leftovers.length > 0
                            chip: true
                            danger: true
                            text: qsTr("Delete…")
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

            // ── Settings, read only
            ColumnLayout {
                spacing: 8
                Text {
                    visible: !shadowMount.settings.read
                    Layout.fillWidth: true
                    wrapMode: Text.WordWrap
                    color: Theme.text
                    font.pixelSize: 13
                    text: qsTr("Its settings could not be read.")
                }
                // Label and value rows, as the status panel shows its own.
                Repeater {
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
                    delegate: RowLayout {
                        required property var modelData
                        Layout.fillWidth: true
                        spacing: 16
                        Text {
                            Layout.preferredWidth: 190
                            Layout.alignment: Qt.AlignTop
                            wrapMode: Text.WordWrap
                            textFormat: Text.PlainText
                            text: modelData[0]
                            color: Theme.textSecondary
                            font.pixelSize: 13
                        }
                        Text {
                            Layout.fillWidth: true
                            wrapMode: Text.WordWrap
                            textFormat: Text.PlainText
                            text: modelData[1]
                            color: Theme.text
                            font.pixelSize: 13
                        }
                    }
                }
                Text {
                    Layout.fillWidth: true
                    wrapMode: Text.WordWrap
                    color: Theme.textSecondary
                    font.pixelSize: 11
                    text: qsTr("Read only: change them on the console. Its network share settings are not read by this app.")
                }
                Item { Layout.fillHeight: true }
            }
        }
        Item { visible: !root.found; Layout.fillHeight: true }
    }
}
