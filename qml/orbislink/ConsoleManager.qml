// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Every console saved on this PC, in the settings: switch to one, rename
// it, change its IP, remove it, forget this PC's Remote Play registration
// on it, or add a new one. One card, a row per console: its kind on a disc,
// its name, address and tags, a line on how it is set up, and its actions
// at the right (under the words when they do not fit beside them).
//
// The registration is tied to the console by its host-id (the MAC it
// reports in discovery), which is learned the first time the console
// answers. Registrations whose console is not in the list any more are
// shown at the end, so they can still be forgotten.
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic
import QtQuick.Layouts

ColumnLayout {
    id: manager
    spacing: 0

    readonly property bool hasStream: typeof stream !== "undefined" && stream !== null
    readonly property var registrations: hasStream ? stream.registrations : []
    // The console a Remote Play session is on ("" when none). Another can be
    // made the one in use meanwhile (the session stays on its own), but that
    // one is not edited, forgotten or removed until the session ends.
    readonly property var sessionAddresses: window.sessionAddresses
    readonly property bool sessionActive: sessionAddresses.length > 0
    function inSession(entry) { return window.inSession(entry.address) }
    readonly property string sessionLock: qsTr("End the Remote Play session first: it is running on "
                                               + "this console.")
    readonly property string sessionConsoleName: {
        var names = []
        for (var j = 0; j < sessionAddresses.length; ++j) {
            var name = sessionAddresses[j]
            for (var i = 0; i < app.consoles.length; ++i)
                if (app.consoles[i].address === sessionAddresses[j])
                    name = app.consoles[i].name
            names.push(name)
        }
        return names.join(qsTr(" and "))
    }

    // The address of the row being edited ("" when none), and the one
    // waiting for a second click to confirm a removal or a forget.
    property string editing: ""
    property string confirming: ""
    property string confirmingAction: ""

    function sameId(a, b) {
        return a !== undefined && b !== undefined && a.length > 0
            && a.toUpperCase() === b.toUpperCase()
    }

    // The host-id of a saved console: the stored one or, for the console in
    // use, the one it has just reported.
    function hostIdOf(entry) {
        if (entry.hostId && entry.hostId.length > 0)
            return entry.hostId
        // Remote Play's console only: the host-id it reported is that one's.
        if (hasStream && entry.address === stream.address)
            return stream.hostId
        return ""
    }

    function registrationOf(entry) {
        var id = hostIdOf(entry)
        for (var i = 0; i < registrations.length; ++i)
            if (sameId(registrations[i].hostId, id))
                return registrations[i]
        return null
    }

    // Registrations with no console in the list to show them against.
    readonly property var orphans: {
        var out = []
        var items = app.consoles
        for (var i = 0; i < registrations.length; ++i) {
            var matched = false
            for (var j = 0; j < items.length; ++j)
                if (sameId(registrations[i].hostId, hostIdOf(items[j])))
                    matched = true
            if (!matched)
                out.push(registrations[i])
        }
        return out
    }

    // The saved Account IDs as the dropdown lists them: "none" first.
    readonly property var accountChoices: {
        var out = [{ label: qsTr("No Account ID"), accountId: "" }]
        var items = app.accounts
        for (var i = 0; i < items.length; ++i)
            out.push(items[i])
        return out
    }

    // The console providers installs can go through: Automatic, or one only.
    readonly property var providerChoices: {
        var out = [{ id: "auto", name: qsTr("Automatic"), versions: "" }]
        var items = app.consoleProviders()
        for (var i = 0; i < items.length; ++i)
            out.push(items[i])
        return out
    }

    function providerIndex(id) {
        for (var i = 0; i < providerChoices.length; ++i)
            if (providerChoices[i].id === id)
                return i
        return 0
    }

    function accountIndex(accountId) {
        for (var i = 0; i < accountChoices.length; ++i)
            if (accountChoices[i].accountId === accountId)
                return i
        return 0
    }

    // The actions live here and not in the rows: changing the list rebuilds
    // the rows, and a handler whose row has just been destroyed stops
    // halfway (the edit form would stay open, empty).
    // Whether a saved console answers on FTP (see StreamArea.ftpOk).
    function ftpOk(entry) {
        return entry.active ? app.ftpState === "available"
                            : app.ftpReachable[entry.address] === true
    }

    // The Remote Play PINs are not here: the console's own PIN is asked for
    // when it is needed — the 8-digit one in registration, the 4-digit
    // passcode while connecting — and the passcode is remembered then.
    function saveEdit(oldAddress, name, address, accountId, startMode, providerId) {
        var target = address.trim()
        if (!app.updateConsole(oldAddress, name, target))
            return
        editing = ""
        app.setConsoleAccount(target, accountId)
        app.setConsoleStartMode(target, startMode)
        app.setConsoleProvider(target, providerId)
    }

    function confirmForget(key, hostId) {
        if (isConfirming(key, "forget")) {
            confirming = ""
            stream.forgetRegistration(hostId)
        } else {
            askConfirm(key, "forget")
        }
    }

    // By its id: another console may have its address by the second click.
    function confirmRemove(entry) {
        var why = app.staysInList(entry.address)
        if (why.length > 0) {
            confirming = ""
            app.notify(qsTr("Consoles"), why, true)
        } else if (isConfirming(entry.id, "remove")) {
            confirming = ""
            app.removeConsole(entry.address)
        } else {
            askConfirm(entry.id, "remove")
        }
    }

    function askConfirm(key, action) {
        confirming = key
        confirmingAction = action
        confirmTimer.restart()
    }

    function isConfirming(key, action) {
        return confirming === key && confirmingAction === action
    }

    Timer {
        id: confirmTimer
        interval: 4000
        onTriggered: { manager.confirming = ""; manager.confirmingAction = "" }
    }

    // A form's field name, and a note under a field.
    component FieldName: Text {
        textFormat: Text.PlainText
        Layout.preferredWidth: Theme.fieldNameWidth
        Layout.alignment: Qt.AlignTop
        Layout.topMargin: Theme.space2
        color: Theme.textSecondary
        font: Theme.typeBody
        wrapMode: Text.WordWrap
    }
    component FieldNote: Text {
        textFormat: Text.PlainText
        Layout.fillWidth: true
        wrapMode: Text.WordWrap
        color: Theme.textSecondary
        font: Theme.typeCaption
    }

    // The width of a row of buttons on one line (read in a binding: it
    // follows every button's width and visibility).
    function lineWidth(items) {
        var sum = 0, n = 0
        for (var i = 0; i < items.length; ++i)
            if (items[i].visible) {
                sum += items[i].implicitWidth
                ++n
            }
        return Math.ceil(sum + Math.max(0, n - 1) * Theme.space2)
    }

    // ── Your consoles: the group's label, with Add on its right.
    RowLayout {
        Layout.fillWidth: true
        Layout.topMargin: Theme.space6
        Layout.bottomMargin: Theme.space2
        spacing: Theme.space4
        Eyebrow {
            Layout.fillWidth: true
            text: qsTr("Your consoles")
        }
        StyledButton {
            chip: true
            text: qsTr("Add console…")
            iconName: "plus"
            onClicked: addDialog.open()
        }
    }

    // While a session runs, say why the console in use cannot change.
    Banner {
        visible: manager.sessionActive
        Layout.fillWidth: true
        Layout.bottomMargin: Theme.space2
        tone: "warn"
        text: qsTr("Remote Play is running on %1. Another console can be used meanwhile (FTP, "
                   + "installing and the pages move to it; the picture stays); %1 cannot be edited, "
                   + "forgotten or removed until the session ends.").arg(manager.sessionConsoleName)
    }

    Plate {
        Layout.fillWidth: true
        implicitHeight: consoleColumn.implicitHeight

        Column {
            id: consoleColumn
            x: Theme.cardPadding
            width: parent.width - 2 * Theme.cardPadding

            Repeater {
                model: app.consoles

                delegate: Item {
                    id: row
                    required property var modelData
                    required property int index
                    readonly property bool isEditing: manager.editing === modelData.address
                    readonly property var registration: manager.registrationOf(modelData)
                    readonly property string kindText: modelData.type === "ps5" ? "PS5"
                        : modelData.type === "ps4" ? "PS4" : "?"
                    readonly property bool ftpHere: manager.ftpOk(modelData)
                    // The words' column starts after the disc.
                    readonly property real textX: Theme.controlHeightLarge + Theme.space3
                    readonly property real actionsWidth: manager.lineWidth(actions.children)
                    // The actions beside the words while the words keep a fair column.
                    readonly property bool inline: width - textX - Theme.space4 - actionsWidth >= 220

                    width: consoleColumn.width
                    height: isEditing ? editForm.implicitHeight + 2 * Theme.space4
                          : inline ? Math.max(Theme.controlHeightLarge, words.implicitHeight, actions.height) + 2 * Theme.space3
                          : words.implicitHeight + Theme.space2 + actions.height + 2 * Theme.space3

                    Rectangle {
                        visible: row.index > 0
                        x: -Theme.cardPadding
                        width: row.width + 2 * Theme.cardPadding
                        height: Theme.hairline
                        color: Theme.divider
                    }

                    // The kind, on a disc: the console in use's on the selection fill.
                    Rectangle {
                        visible: !row.isEditing
                        x: 0
                        y: Math.round(row.inline ? (row.height - height) / 2 : Theme.space3)
                        width: Theme.controlHeightLarge
                        height: width
                        radius: Theme.corner(width)
                        color: row.modelData.active ? Theme.selectionFill : Theme.surfaceSunken
                        border.width: Theme.hairline
                        border.color: row.modelData.active ? Theme.selectionEdge : Theme.strokeSubtle
                        Text {
                            textFormat: Text.PlainText
                            anchors.centerIn: parent
                            text: row.kindText
                            color: row.modelData.active ? Theme.selectionText : Theme.textPrimary
                            font: Theme.typeChip
                        }
                    }

                    ColumnLayout {
                        id: words
                        visible: !row.isEditing
                        x: row.textX
                        y: Math.round(row.inline ? (row.height - implicitHeight) / 2 : Theme.space3)
                        width: row.width - x - (row.inline ? row.actionsWidth + Theme.space4 : 0)
                        spacing: 2

                        // The name and the address; the tags beside them or, where
                        // a long address leaves no room, on a line of their own.
                        Flow {
                            Layout.fillWidth: true
                            spacing: Theme.space2
                            Row {
                                height: Theme.tagHeight
                                spacing: Theme.space2
                                ElideText {
                                    y: Math.round((parent.height - height) / 2)
                                    width: Math.min(Math.ceil(implicitWidth) + 1,
                                                    words.width - addressLabel.width - parent.spacing)
                                    text: row.modelData.name
                                    color: Theme.textPrimary
                                    font: Theme.typeBodyStrong
                                }
                                Text {
                                    id: addressLabel
                                    textFormat: Text.PlainText
                                    y: Math.round((parent.height - height) / 2)
                                    width: Math.ceil(implicitWidth)
                                    text: row.modelData.address
                                    color: Theme.textSecondary
                                    font: Theme.typeMonoSmall
                                }
                            }
                            Tag {
                                visible: row.modelData.active
                                tone: "ok"
                                iconName: "check"
                                text: qsTr("In use")
                            }
                            // The jailbreak, as on the console's card.
                            Tag {
                                visible: row.ftpHere
                                tone: "brass"
                                text: app.jailbreaks[row.modelData.address] || "HEN"
                                readonly property string note: app.jailbreakNotes[row.modelData.address] || ""
                                HoverHandler { id: henHover }
                                ToolTip.visible: henHover.hovered && note.length > 0
                                ToolTip.delay: Theme.tooltipDelay
                                ToolTip.text: note
                            }
                        }
                        // How it is set up, a fact to a line.
                        Text {
                            textFormat: Text.PlainText
                            Layout.fillWidth: true
                            wrapMode: Text.Wrap
                            text: [row.registration ? qsTr("Registered for Remote Play")
                                   : manager.hostIdOf(row.modelData).length > 0 ? qsTr("Not registered")
                                   : qsTr("Registration unknown until it answers"),
                                   row.modelData.accountLabel.length > 0
                                   ? qsTr("Account ID: %1").arg(row.modelData.accountLabel)
                                   : qsTr("No Account ID chosen"),
                                   row.modelData.startMode === "ftp" && row.ftpHere
                                   ? qsTr("Starts with FTP") : qsTr("Starts with Remote Play")]
                                  .join("\n")
                            color: Theme.textSecondary
                            font: Theme.typeCaption
                        }
                    }

                    // Its actions: beside the words, or under them when they do not fit.
                    Flow {
                        id: actions
                        visible: !row.isEditing
                        x: row.inline ? row.width - width : row.textX
                        y: row.inline ? Math.round((row.height - height) / 2)
                                      : words.y + words.implicitHeight + Theme.space2
                        width: row.inline ? row.actionsWidth + 1 : row.width - row.textX
                        spacing: Theme.space2

                        StyledButton {
                            visible: !row.modelData.active
                            text: qsTr("Use")
                            iconName: "check"
                            chip: true
                            // The same rule as the console menus: not while
                            // transfers or a conversion would be cut.
                            onClicked: {
                                var block = app.consoleSwitchBlock()
                                if (block.length > 0)
                                    toast.show(block, true)
                                else
                                    app.selectConsole(row.modelData.address)
                            }
                        }
                        StyledButton {
                            readonly property bool locked: manager.inSession(row.modelData)
                            enabled: !locked
                            text: qsTr("Edit")
                            iconName: "pencil"
                            chip: true
                            ToolTip.visible: hovered && locked
                            ToolTip.delay: Theme.tooltipDelay
                            ToolTip.text: manager.sessionLock
                            onClicked: {
                                nameEdit.text = row.modelData.name
                                addressEdit.text = row.modelData.address
                                accountBox.currentIndex = manager.accountIndex(row.modelData.accountId)
                                startBox.currentIndex = row.modelData.startMode === "ftp"
                                                        && manager.ftpOk(row.modelData) ? 1 : 0
                                providerBox.currentIndex = manager.providerIndex(row.modelData.provider)
                                manager.editing = row.modelData.address
                            }
                        }
                        StyledButton {
                            visible: row.registration !== null
                            enabled: !manager.inSession(row.modelData)
                            danger: manager.isConfirming(row.modelData.address, "forget")
                            text: manager.isConfirming(row.modelData.address, "forget")
                                  ? qsTr("Confirm?") : qsTr("Forget registration")
                            chip: true
                            ToolTip.visible: hovered
                            ToolTip.delay: Theme.tooltipDelay
                            ToolTip.text: qsTr("Removes this PC's Remote Play registrations on this console, "
                                               + "every account's. Connecting again will need a new PIN.")
                            onClicked: manager.confirmForget(row.modelData.address, row.registration.hostId)
                        }
                        StyledButton {
                            readonly property bool locked: manager.inSession(row.modelData)
                            danger: true
                            enabled: app.consoles.length > 1 && !locked
                            text: manager.isConfirming(row.modelData.id, "remove")
                                  ? qsTr("Confirm?") : qsTr("Remove")
                            iconName: "trash"
                            chip: true
                            ToolTip.visible: hovered
                            ToolTip.delay: Theme.tooltipDelay
                            ToolTip.text: locked ? manager.sessionLock
                                : app.consoles.length > 1
                                ? qsTr("Removes it from the list. The Remote Play registration stays until you forget it.")
                                : qsTr("The only console in the list cannot be removed.")
                            onClicked: manager.confirmRemove(row.modelData)
                        }
                    }

                    // Editing: this console's name, IP, account, start and provider,
                    // labels in one column and fields in the other.
                    GridLayout {
                        id: editForm
                        visible: row.isEditing
                        x: 0
                        y: Theme.space4
                        width: row.width
                        columns: 2
                        columnSpacing: Theme.space4
                        rowSpacing: Theme.space2

                        Eyebrow {
                            Layout.columnSpan: 2
                            Layout.bottomMargin: Theme.space1
                            text: qsTr("Edit console")
                        }

                        FieldName { text: qsTr("Name") }
                        StyledField { id: nameEdit; Layout.fillWidth: true }

                        FieldName { text: qsTr("IP address") }
                        StyledField {
                            id: addressEdit
                            Layout.fillWidth: true
                            mono: true
                            placeholderText: "192.0.2.42"
                        }

                        FieldName { text: qsTr("Account ID") }
                        StyledCombo {
                            id: accountBox
                            Layout.fillWidth: true
                            model: manager.accountChoices.map(function (a) { return a.label })
                        }

                        // What a click on the console's card starts.
                        FieldName { text: qsTr("Start with") }
                        StyledCombo {
                            id: startBox
                            Layout.fillWidth: true
                            // Without FTP on the console there is nothing to choose.
                            readonly property bool ftpHere: manager.ftpOk(row.modelData)
                            enabled: ftpHere
                            model: [qsTr("Remote Play (with FTP and the installer)"), qsTr("FTP only")]
                            onFtpHereChanged: if (!ftpHere) currentIndex = 0
                        }

                        Item { implicitWidth: 1; visible: !startBox.ftpHere }
                        FieldNote {
                            visible: !startBox.ftpHere
                            text: qsTr("This console is not answering on FTP, so it starts with Remote Play. "
                                       + "FTP needs a jailbreak with its FTP server on.")
                                  + (row.modelData.active ? "\n" + app.ftpWays : "")
                        }

                        // Which console provider installs go through.
                        FieldName { text: qsTr("Provider") }
                        StyledCombo {
                            id: providerBox
                            Layout.fillWidth: true
                            model: manager.providerChoices.map(function (p) { return p.name })
                        }

                        Item { implicitWidth: 1 }
                        FieldNote {
                            readonly property var chosen: manager.providerChoices[providerBox.currentIndex] || {}
                            text: providerBox.currentIndex === 0
                                  ? qsTr("Installs go through the first provider on the console that offers them; "
                                         + "without one, send the package over FTP and install it on the console.")
                                  : chosen.versions.length > 0
                                  ? qsTr("Only this provider is used. Versions checked: %1").arg(chosen.versions)
                                  : qsTr("Only this provider is used.")
                        }

                        RowLayout {
                            Layout.columnSpan: 2
                            Layout.fillWidth: true
                            Layout.topMargin: Theme.space2
                            spacing: Theme.space2
                            Item { Layout.fillWidth: true }
                            StyledButton {
                                text: qsTr("Cancel")
                                onClicked: manager.editing = ""
                            }
                            StyledButton {
                                text: qsTr("Save")
                                primary: true
                                onClicked: manager.saveEdit(row.modelData.address, nameEdit.text, addressEdit.text,
                                    manager.accountChoices[accountBox.currentIndex].accountId,
                                    // Locked: what was chosen before stays stored, for when FTP appears.
                                    startBox.enabled ? (startBox.currentIndex === 1 ? "ftp" : "remoteplay")
                                                     : row.modelData.startMode,
                                    manager.providerChoices[providerBox.currentIndex].id)
                            }
                        }
                    }
                }
            }
        }
    }

    // What the console in use said about itself, read-only.
    ConsoleStatus {
        Layout.fillWidth: true
    }

    // Registrations left behind by consoles that are no longer in the list.
    Eyebrow {
        visible: manager.orphans.length > 0
        Layout.fillWidth: true
        Layout.topMargin: Theme.space6
        Layout.bottomMargin: Theme.space2
        text: qsTr("Registered on this PC, but not in the list")
    }

    Plate {
        visible: manager.orphans.length > 0
        Layout.fillWidth: true
        implicitHeight: orphanColumn.implicitHeight

        Column {
            id: orphanColumn
            x: Theme.cardPadding
            width: parent.width - 2 * Theme.cardPadding

            Repeater {
                model: manager.orphans

                delegate: Item {
                    id: orphan
                    required property var modelData
                    required property int index
                    width: orphanColumn.width
                    height: Theme.rowHeightTwoLine
                    Rectangle {
                        visible: orphan.index > 0
                        x: -Theme.cardPadding
                        width: orphan.width + 2 * Theme.cardPadding
                        height: Theme.hairline
                        color: Theme.divider
                    }
                    RowLayout {
                        anchors.fill: parent
                        spacing: Theme.space3
                        ElideText {
                            Layout.fillWidth: true
                            text: (orphan.modelData.name.length > 0 ? orphan.modelData.name : qsTr("Console"))
                                  + "  ·  " + (orphan.modelData.ps5 ? "PS5" : "PS4")
                                  + "  ·  " + orphan.modelData.hostId
                            color: Theme.textPrimary
                            font: Theme.typeMonoSmall
                        }
                        StyledButton {
                            chip: true
                            danger: manager.isConfirming(orphan.modelData.hostId, "forget")
                            text: manager.isConfirming(orphan.modelData.hostId, "forget")
                                  ? qsTr("Confirm?") : qsTr("Forget registration")
                            onClicked: manager.confirmForget(orphan.modelData.hostId, orphan.modelData.hostId)
                        }
                    }
                }
            }
        }
    }

    AddConsoleDialog {
        id: addDialog
        selectAfterAdd: false
    }
}
