// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The console in use as this app last found it: each service it talks to,
// up or down and why, and what those services said about the console —
// firmware and the game running (Remote Play's discovery), the jailbreak
// and its FTP server (FTP's greeting and the folders in /data), the room
// left on its disks (FTP's AVBL, where the server says it) and the address.
//
// Read-only, and nothing is asked of the console for it: there is no
// common way to read a PS4's or PS5's state, so what a console's services
// do not say is shown as not available, never guessed.
//
// One line per service (its state's icon and word, a port in the mono) and
// per fact; the providers, the FTP server's greeting, the game running and
// the address behind "Technical details". Then health and safety, on a card
// of its own, with its actions in a row that wraps.
import QtQuick
import QtQuick.Layouts

Column {
    id: panel

    readonly property bool hasStream: typeof stream !== "undefined" && stream !== null
    readonly property string address: app.consoleAddress
    // Remote Play's discovery is about this console only when its console is
    // the one in use (a session can be on another).
    readonly property bool discoveryHere: hasStream && stream.address === address
    readonly property bool ps5: {
        for (var i = 0; i < app.consoles.length; ++i)
            if (app.consoles[i].address === address)
                return app.consoles[i].type === "ps5"
        return false
    }
    // Read again whenever a service or the file list's totals change.
    readonly property var details: {
        app.ftpState; app.installerState; app.remotePlayState; app.ftpSpace; app.jailbreaks
        return app.consoleStatusDetails()
    }
    readonly property bool hasNova: typeof nova !== "undefined" && nova !== null
    // The console's identity for its NOVA pairing: its Remote Play host-id, once it answered.
    readonly property string consoleId: {
        for (var i = 0; i < app.consoles.length; ++i)
            if (app.consoles[i].address === address)
                return app.consoles[i].hostId
        return ""
    }
    // Where the Bridge answered (0: it did not), and whether this build can pair with it.
    readonly property int novaPort: details.novaPort || 0
    // The console's FTP server (the jailbreak's), where NOVA's files are: where it answered, else the setting.
    readonly property int ftpPort: details.ftpPort || app.settingsMap().ftpPort || 2121
    readonly property bool novaPairable: novaPort > 0 && hasNova && nova.built
    readonly property bool novaPaired: hasNova && (nova.pairedConsoles, nova.pairedWith(consoleId, address))
    // Logs in once the Bridge answers on a paired console, to show what it grants.
    function noticeBridge() {
        if (hasNova)
            nova.noticeBridge(consoleId, address, novaPort)
    }
    onNovaPortChanged: noticeBridge()
    onAddressChanged: noticeBridge()
    onConsoleIdChanged: noticeBridge()
    Component.onCompleted: noticeBridge()

    // The Bridge's own manifest after login: what this PC may use.
    function novaNote() {
        if (!hasNova)
            return ""
        if (nova.sessionAddress !== address)
            return nova.messageIsError ? nova.message : ""
        var usable = [], refused = [], missing = []
        var items = nova.capabilities
        for (var i = 0; i < items.length; ++i) {
            var item = items[i]
            if (item.usable)
                usable.push(item.id)
            else if (item.supported && item.available)
                refused.push(qsTr("%1 (needs %2)").arg(item.id).arg(item.permission))
            else
                missing.push(item.supported ? qsTr("%1 (not available now)").arg(item.id)
                                            : qsTr("%1 (not supported)").arg(item.id))
        }
        var lines = [qsTr("Granted: %1").arg(nova.grantedScopes.join(", "))]
        if (usable.length > 0)
            lines.push(qsTr("Usable: %1").arg(usable.join(", ")))
        if (refused.length > 0)
            lines.push(qsTr("Not granted: %1").arg(refused.join(", ")))
        if (missing.length > 0)
            lines.push(qsTr("Not usable: %1").arg(missing.join(", ")))
        return lines.join("\n")
    }

    function capabilityName(id) {
        switch (id) {
        case "install": return qsTr("install")
        case "uninstall": return qsTr("uninstall")
        case "installQueue": return qsTr("install queue")
        case "status": return qsTr("status")
        case "events": return qsTr("events")
        case "restMode": return qsTr("rest mode")
        case "klog": return qsTr("kernel log")
        case "saves": return qsTr("saves")
        case "files": return qsTr("files")
        case "notify": return qsTr("notifications")
        }
        return id
    }

    // A provider's line: what it offers, what is not answering, and what its
    // version was not checked for (that action only is off). NOVA's status
    // and events are its manifest's, once this PC logged in.
    // Each provider's checked versions, by id (docs/PROVIDERS.md).
    readonly property var providerVersions: {
        var out = {}
        var items = app.consoleProviders()
        for (var i = 0; i < items.length; ++i)
            out[items[i].id] = items[i].versions
        return out
    }

    function providerNote(provider) {
        var session = provider.id === "nova" && hasNova && nova.sessionAddress === address
        var offered = [], silent = [], untested = []
        var items = provider.capabilities || []
        for (var i = 0; i < items.length; ++i) {
            var item = items[i]
            var support = session && nova.providerSupport[item.id] ? nova.providerSupport[item.id] : item.support
            var name = capabilityName(item.id)
            if (support === "supported" && item.reach !== "silent")
                offered.push(item.port > 0 ? qsTr("%1 (port %2)").arg(name).arg(item.port) : name)
            else if (support === "supported")
                silent.push(name + ": " + item.note)
            else if (support === "untested")
                untested.push(name + ": " + item.note)
        }
        var lines = [qsTr("Told apart by: %1").arg(provider.detectedBy)]
        if (offered.length > 0)
            lines.push(qsTr("Offers: %1").arg(offered.join(", ")))
        if (!session && provider.capabilitiesUnknown.length > 0)
            lines.push(provider.capabilitiesUnknown)
        if (silent.length > 0)
            lines.push(qsTr("Not answering: %1").arg(silent.join("  ·  ")))
        if (untested.length > 0)
            lines.push(qsTr("Version not checked: %1").arg(untested.join("  ·  ")))
        if (providerVersions[provider.id])
            lines.push(qsTr("Versions checked: %1").arg(providerVersions[provider.id]))
        return lines.join("\n")
    }

    function sizeText(bytes) {
        if (bytes >= 1073741824)
            return qsTr("%1 GB").arg((bytes / 1073741824).toFixed(1))
        return qsTr("%1 MB").arg(Math.round(bytes / 1048576))
    }

    function stateWord(state) {
        if (state === "available")
            return qsTr("Answers")
        if (state === "checking")
            return qsTr("Checking…")
        if (state === "unavailable")
            return qsTr("Not answering")
        if (state === "not-applicable")
            return qsTr("Not running")
        return qsTr("Not checked yet")
    }
    function stateIcon(state) {
        return state === "available" ? "check-circle" : state === "checking" ? "loader"
             : state === "unavailable" ? "circle-x" : "info"
    }
    function stateTone(state) {
        return state === "available" ? Theme.okText : state === "unavailable" ? Theme.errorText
             : Theme.textSecondary
    }

    // The console's name, for the group's label.
    readonly property string consoleName: {
        for (var i = 0; i < app.consoles.length; ++i)
            if (app.consoles[i].address === address)
                return app.consoles[i].name
        return address
    }
    // The technical details are folded until asked for, and stay as they
    // were last left.
    readonly property bool technical: app.showTechnicalDetails
    function toggleTechnical() { app.setShowTechnicalDetails(!technical) }

    readonly property var rows: {
        var out = []
        // The console providers found (NOVA, GoldHEN, nexHEN, etaHEN, Prospero
        // Manager); FTP and install by hand when none is.
        var providers = details.providers || []
        var found = 0
        for (var p = 0; p < providers.length; ++p) {
            var provider = providers[p]
            if (!provider.present || provider.id === "generic")
                continue
            ++found
            out.push({ label: qsTr("Provider"), state: "", technical: true,
                       value: provider.name + (provider.version.length > 0 ? " " + provider.version : ""),
                       note: providerNote(provider) })
        }
        if (found === 0)
            out.push({ label: qsTr("Provider"), state: "", technical: true,
                       value: providers.length > 0 ? qsTr("none told apart: FTP and install by hand")
                                                   : qsTr("not known yet"),
                       note: "" })
        // The NOVA pairing, when a Bridge answered or this PC is paired.
        if (novaPort > 0 || novaPaired) {
            var session = hasNova && nova.sessionAddress === address
            out.push({ label: qsTr("NOVA"), state: "",
                       value: !novaPaired ? (novaPairable ? qsTr("not paired") : qsTr("this build cannot pair"))
                            : session ? qsTr("paired · Bridge %1").arg(nova.bridgeVersion)
                            : nova.busy ? qsTr("paired · logging in…")
                            : novaPort > 0 ? qsTr("paired") : qsTr("paired · the Bridge does not answer"),
                       note: novaPaired ? novaNote() : "" })
        }
        // Remote Play and what its discovery says.
        out.push({ label: qsTr("Remote Play"), state: app.remotePlayState,
                   value: stateWord(app.remotePlayState),
                   note: app.remotePlayState === "available" ? "" : app.remotePlayHint })
        out.push({ label: qsTr("Firmware"), state: "",
                   value: app.consoleFirmware.length > 0 ? app.consoleFirmware
                                                         : qsTr("not known: Remote Play's search has not answered"),
                   note: "" })
        var running = discoveryHere ? stream.runningApp : ""
        var runningId = discoveryHere ? stream.runningAppTitleId : ""
        out.push({ label: qsTr("Running"), state: "", technical: true,
                   value: running.length > 0 ? (runningId.length > 0 ? running + "  ·  " + runningId : running)
                        : discoveryHere && stream.consoleState === "ready" ? qsTr("nothing (home screen)")
                        : qsTr("not known: only Remote Play's search says it"),
                   note: "" })
        // FTP: its port, its server and the jailbreak behind it.
        var ftpUp = app.ftpState === "available"
        out.push({ label: qsTr("FTP"), state: app.ftpState, value: stateWord(app.ftpState),
                   detail: ftpUp && details.ftpPort > 0 ? qsTr("port %1").arg(details.ftpPort) : "",
                   note: ftpUp ? "" : app.ftpHint })
        if (ftpUp) {
            var server = details.ftpServer.length > 0
                ? details.ftpServer + (details.ftpServerVersion.length > 0 ? " " + details.ftpServerVersion : "")
                : details.ftpGreeting.length > 0 ? qsTr("not named in its greeting") : qsTr("no greeting")
            out.push({ label: qsTr("FTP server"), state: "", value: server, note: details.ftpGreeting, mono: true,
                       technical: true })
            var hen = app.jailbreaks[address] || ""
            var henVersion = app.henVersions[address] || ""
            // Its folders in /data not found, but the FTP server it runs
            // names it: that says which, without two rows that disagree.
            if (hen === "HEN" && (details.ftpServer === "GoldHEN" || details.ftpServer === "etaHEN")) {
                hen = details.ftpServer
                henVersion = details.ftpServerVersion
            }
            out.push({ label: qsTr("Jailbreak"), state: "",
                       value: hen.length === 0 ? qsTr("not looked at yet")
                            : hen === "HEN" ? qsTr("not told apart: no GoldHEN or etaHEN folder found in /data")
                            : henVersion.length > 0 ? hen + " " + henVersion
                            : qsTr("%1 (its greeting gives no version)").arg(hen),
                       note: "" })
        } else {
            out.push({ label: qsTr("Jailbreak"), state: "",
                       value: qsTr("not known: it is read through FTP"), note: "" })
        }
        // Free space: AVBL, where the server says it.
        var disks = details.freeSpace
        var free = []
        for (var i = 0; i < disks.length; ++i)
            free.push(qsTr("%1 free on %2").arg(sizeText(disks[i].bytes)).arg(disks[i].disk))
        out.push({ label: qsTr("Free space"), state: "",
                   value: free.length > 0 ? free.join("  ·  ")
                        : !ftpUp ? qsTr("not known: it is read through FTP")
                        : details.freeSpaceRefused ? qsTr("not available on this console: its FTP server does not say it (AVBL)")
                        : qsTr("not known yet: open a disk in Files"),
                   note: "" })
        // The installer.
        // The installer: the provider installs go through now.
        var via = details.installVia || {}
        out.push({ label: qsTr("Installer"), state: app.installerState, value: stateWord(app.installerState),
                   detail: app.installerState !== "available" ? ""
                         : via.name ? qsTr("%1 · port %2").arg(via.name).arg(via.port)
                         : qsTr("port %1").arg(details.installerPort),
                   note: app.installerState !== "available" ? app.installerHint
                         : details.providerChoice && details.providerChoice !== "auto"
                         ? qsTr("Chosen in this console's settings: only this provider is used.") : "" })
        if (ps5 && details.titanCore.length > 0)
            out.push({ label: qsTr("Titan Core"), state: "", value: details.titanCore, note: "", technical: true })
        // Where it is.
        var where = address
        if (discoveryHere && stream.hostId.length > 0)
            where += "  ·  " + qsTr("host-id %1").arg(stream.hostId)
        out.push({ label: qsTr("Address"), state: "", value: where, note: "", technical: true })
        return out
    }

    readonly property var mainRows: rows.filter(function (r) { return r.technical !== true })
    readonly property var technicalRows: rows.filter(function (r) { return r.technical === true })

    visible: address.length > 0
    spacing: 0

    // One line of the card: the name in its column, then the state's icon and
    // word (a service) or the fact, a detail in the mono, and why, under it.
    // Plain positioners, not layouts: Qt 6.4's layout engine crashed
    // rearranging nested layouts made by a Repeater when the window was
    // narrow (QQuickGridLayoutBase::rearrange), with this panel only.
    component StatusLine: Item {
        id: line
        required property var modelData
        required property int index
        readonly property bool service: modelData.state.length > 0
        // The divider over it: every line but the card's first.
        property bool divided: index > 0
        readonly property real valueX: Theme.fieldNameWidth + Theme.space4
        width: parent ? parent.width : 0
        height: Math.max(Theme.rowHeight, values.height + 2 * Theme.space2 + 2)

        Rectangle {
            visible: line.divided
            x: -Theme.cardPadding
            width: line.width + 2 * Theme.cardPadding
            height: Theme.hairline
            color: Theme.divider
        }
        Text {
            x: 0
            y: values.y
            width: Theme.fieldNameWidth
            text: line.modelData.label
            color: Theme.textSecondary
            font: Theme.typeBody
            elide: Text.ElideRight
        }
        Icon {
            visible: line.service
            x: line.valueX
            y: values.y + Math.round((Theme.lineBody - height) / 2)
            name: panel.stateIcon(line.modelData.state)
            spinning: line.modelData.state === "checking"
            size: Theme.iconControl
            color: panel.stateTone(line.modelData.state)
        }
        Column {
            id: values
            x: line.valueX + (line.service ? Theme.iconControl + Theme.space2 : 0)
            y: Theme.space2 + 1
            width: Math.max(0, line.width - x)
            spacing: 2
            Flow {
                width: values.width
                spacing: Theme.space2
                // What the console's services said (its FTP greeting, a game's
                // name): never read as rich text, which could load a remote picture.
                Text {
                    width: Math.min(implicitWidth, values.width)
                    wrapMode: Text.Wrap
                    textFormat: Text.PlainText
                    text: line.modelData.value
                    color: line.service ? panel.stateTone(line.modelData.state) : Theme.textPrimary
                    font: line.service ? Theme.typeBodyStrong : Theme.typeBody
                }
                Text {
                    visible: (line.modelData.detail || "").length > 0
                    width: Math.min(implicitWidth, values.width)
                    height: Theme.lineBody
                    verticalAlignment: Text.AlignVCenter
                    textFormat: Text.PlainText
                    text: line.modelData.detail || ""
                    color: Theme.textSecondary
                    font: Theme.typeMonoSmall
                    elide: Text.ElideRight
                }
            }
            Text {
                width: values.width
                visible: line.modelData.note.length > 0
                wrapMode: Text.Wrap
                textFormat: Text.PlainText
                text: line.modelData.note
                color: Theme.textSecondary
                font: line.modelData.mono === true ? Theme.typeMonoSmall : Theme.typeCaption
            }
        }
    }

    Eyebrow {
        width: panel.width
        topPadding: Theme.space6
        bottomPadding: Theme.space2
        text: qsTr("%1 now").arg(panel.consoleName)
    }

    Plate {
        width: panel.width
        height: statusColumn.height

        Column {
            id: statusColumn
            x: Theme.cardPadding
            width: parent.width - 2 * Theme.cardPadding

            Repeater {
                model: panel.mainRows
                delegate: StatusLine {}
            }

            // The rest, for whoever wants it: the providers, the server, the address.
            Item {
                id: technicalToggle
                width: statusColumn.width
                height: Theme.rowHeight
                activeFocusOnTab: true
                Accessible.role: Accessible.Button
                Accessible.name: technicalLabel.text
                Accessible.checkable: true
                Accessible.checked: panel.technical
                Accessible.onPressAction: panel.toggleTechnical()
                Accessible.onToggleAction: panel.toggleTechnical()
                Keys.onSpacePressed: panel.toggleTechnical()
                Keys.onReturnPressed: panel.toggleTechnical()

                Rectangle {
                    x: -Theme.cardPadding
                    width: technicalToggle.width + 2 * Theme.cardPadding
                    height: Theme.hairline
                    color: Theme.divider
                }
                Row {
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: Theme.space2
                    Icon {
                        anchors.verticalCenter: parent.verticalCenter
                        name: panel.technical ? "chevron-down" : "chevron-right"
                        size: Theme.iconInline
                        color: Theme.textSecondary
                    }
                    Text {
                        id: technicalLabel
                        anchors.verticalCenter: parent.verticalCenter
                        text: qsTr("Technical details: providers, ports and versions checked")
                        color: technicalMouse.containsMouse ? Theme.textPrimary : Theme.textSecondary
                        font: Theme.typeChip
                    }
                }
                MouseArea {
                    id: technicalMouse
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: panel.toggleTechnical()
                }
                FocusRing {
                    gap: 0
                    radius: Theme.radiusRow
                    visible: technicalToggle.activeFocus
                }
            }

            Repeater {
                model: panel.technical ? panel.technicalRows : []
                // Under the toggle: every one with its divider.
                delegate: StatusLine { divided: true }
            }
        }
    }

    Text {
        width: panel.width
        topPadding: Theme.space2
        wrapMode: Text.WordWrap
        text: qsTr("What its services said, read-only. A console has no common place to ask for more.")
        color: Theme.textSecondary
        font: Theme.typeCaption
    }

    // Health and safety: what the activator leaves open on the network,
    // from its own settings, read only and only when asked.
    Eyebrow {
        width: panel.width
        topPadding: Theme.space6
        bottomPadding: Theme.space2
        text: qsTr("Health and safety")
    }
    Plate {
        width: panel.width
        height: body.height + 2 * Theme.cardPadding

        Column {
            id: body
            x: Theme.cardPadding
            y: Theme.cardPadding
            width: parent.width - 2 * Theme.cardPadding
            spacing: Theme.space2

            // What this app's own firmware table says, with no network: shown at once.
            Column {
                id: adviceBlock
                readonly property var advice: { app.consoleFirmware; app.jailbreaks; app.ftpState; panel.address
                                                return app.firmwareAdvice() }
                width: body.width
                spacing: Theme.space1
                visible: advice.built === true
                Text {
                    width: parent.width
                    wrapMode: Text.WordWrap
                    textFormat: Text.PlainText
                    text: {
                        var a = adviceBlock.advice
                        if ((a.error || "").length > 0)
                            return a.error
                        if (!a.known)
                            return qsTr("Firmware: not known yet. Remote Play's search reports it once the console answers.")
                        var line = a.covered
                                ? qsTr("Firmware %1: this app's table (dated %2) lists %3 for it.").arg(a.firmware).arg(a.tableDate).arg(a.names)
                                : qsTr("Firmware %1: not in this app's table (dated %2).").arg(a.firmware).arg(a.tableDate)
                        if (a.stale)
                            line += " " + qsTr("The table is more than six months old.")
                        return line
                    }
                    color: Theme.textPrimary
                    font: Theme.typeBody
                }
                Text {
                    width: parent.width
                    visible: adviceBlock.advice.warn === true
                    wrapMode: Text.WordWrap
                    textFormat: Text.PlainText
                    Accessible.role: Accessible.AlertMessage
                    Accessible.name: text
                    text: adviceBlock.advice.namesLatest
                          ? qsTr("Updating the firmware will likely remove this console's jailbreak. As of %1, this app's table "
                                 + "lists no public jailbreak for %2. Check the console's automatic-update setting.")
                            .arg(adviceBlock.advice.tableDate).arg(adviceBlock.advice.latest)
                          : qsTr("Updating the firmware can remove this console's jailbreak. Check the console's "
                                 + "automatic-update setting.")
                    color: Theme.warnText
                    font: Theme.typeBodyStrong
                }
            }
            Text {
                width: body.width
                wrapMode: Text.WordWrap
                text: app.consoleEnvBuilt
                      ? qsTr("Reads the activator's settings over FTP, without changing them, and lists the services "
                             + "it leaves open on your network; on a PS5 it also asks ShadowMountPlus's API for its "
                             + "version. None of them was found to ask who connects.")
                      : qsTr("Reads the activator's settings over FTP, without changing them, and lists the services "
                             + "it leaves open on your network. None of them was found to ask who connects.")
                color: Theme.textSecondary
                font: Theme.typeCaption
            }
            Item {
                id: safetyBlock
                readonly property var safety: app.consoleSafety.address === panel.address ? app.consoleSafety : ({})
                visible: safetyColumn.implicitHeight > 0
                width: body.width
                height: safetyColumn.implicitHeight
                Column {
                    id: safetyColumn
                    width: parent.width
                    spacing: Theme.space1
                    Text {
                        width: parent.width
                        visible: safetyBlock.safety.state === "done" || safetyBlock.safety.state === "reading"
                        wrapMode: Text.WordWrap
                        textFormat: Text.PlainText
                        text: safetyBlock.safety.state === "reading" ? qsTr("Reading its settings…")
                              : qsTr("Activator: %1").arg((safetyBlock.safety.activator || "")
                                    + ((safetyBlock.safety.version || "").length > 0 ? " " + safetyBlock.safety.version
                                                                                    : " (" + qsTr("version not known") + ")"))
                        color: Theme.textPrimary
                        font: Theme.typeBody
                    }
                    Text {
                        width: parent.width
                        visible: (safetyBlock.safety.warnings || 0) > 0
                        wrapMode: Text.WordWrap
                        Accessible.role: Accessible.AlertMessage
                        Accessible.name: text
                        text: qsTr("Warning: %n service(s) below give anyone on your network a shell, a debugger or "
                                   + "control of the console, with no password. Use the console only on a network you "
                                   + "trust, and turn off the ones you can in their settings when you do not use them.", "",
                                   safetyBlock.safety.warnings || 0)
                        color: Theme.errorText
                        font: Theme.typeBodyStrong
                    }
                    Text {
                        width: parent.width
                        visible: (safetyBlock.safety.note || "").length > 0
                        wrapMode: Text.WordWrap
                        textFormat: Text.PlainText
                        text: safetyBlock.safety.note || ""
                        color: Theme.textSecondary
                        font: Theme.typeCaption
                    }
                    Repeater {
                        model: safetyBlock.safety.services || []
                        delegate: Text {
                            required property var modelData
                            width: safetyColumn.width
                            wrapMode: Text.WordWrap
                            textFormat: Text.PlainText
                            text: (modelData.warn ? "⚠ " : modelData.enabled ? "● " : "○ ")
                                  + modelData.name + " (" + modelData.port + "): "
                                  + (modelData.alwaysOn ? qsTr("always on") : modelData.enabled ? qsTr("on") : qsTr("off"))
                                  + (modelData.fromDefault ? " · " + qsTr("its default") : "")
                                  + " — " + modelData.what
                            // Red for a shell, a debugger or the command channel; amber for any other service on.
                            color: modelData.warn ? Theme.errorText
                                 : modelData.caution ? Theme.warnText
                                 : modelData.enabled ? Theme.textPrimary : Theme.textSecondary
                            font: Theme.typeCaption
                        }
                    }
                    // ShadowMountPlus (PS5, console environment builds): what its API answered.
                    Text {
                        width: parent.width
                        visible: !!safetyBlock.safety.shadowMount
                        wrapMode: Text.WordWrap
                        textFormat: Text.PlainText
                        text: safetyBlock.safety.shadowMount
                              ? safetyBlock.safety.shadowMount.text + "  ·  " + qsTr("Experimental") : ""
                        color: Theme.textPrimary
                        font: Theme.typeCaption
                    }
                    // Its controls are on its own page (builds with it).
                    StyledButton {
                        visible: !!safetyBlock.safety.shadowMount && typeof shadowMount !== "undefined"
                                 && shadowMount !== null
                        objectName: "settingsOpenShadowMount"
                        chip: true
                        maximumWidth: parent.width
                        iconName: "hard-drive"
                        text: qsTr("Open ShadowMountPlus")
                        // The page is under the settings window: out of its way,
                        // keeping what was typed there (save() also closes it).
                        onClicked: {
                            if (typeof settingsDialog !== "undefined")
                                settingsDialog.save()
                            window.goTo("shadowmount")
                        }
                    }
                    Text {
                        width: parent.width
                        visible: !!safetyBlock.safety.shadowMount && safetyBlock.safety.shadowMount.lan === true
                        wrapMode: Text.WordWrap
                        Accessible.role: Accessible.AlertMessage
                        Accessible.name: text
                        text: qsTr("ShadowMountPlus's API answers any device on your network without a password, and web "
                                   + "pages opened on those devices can use it too. It can move, uninstall and delete "
                                   + "games. Use it only on a network you trust, and turn LAN access off in its settings "
                                   + "when you don't need it.")
                        color: Theme.errorText
                        font: Theme.typeBodyStrong
                    }
                }
            }
            // The actions, in rows that wrap: never past the card's edge.
            Flow {
                width: body.width
                spacing: Theme.space2
                topPadding: Theme.space1
                StyledButton {
                    chip: true
                    maximumWidth: body.width
                    text: qsTr("Check its settings")
                    iconName: "shield-check"
                    enabled: app.consoleSafety.state !== "reading"
                    onClicked: app.checkConsoleSafety()
                }
                // Opt-in: written only when asked, with what identifies anyone taken out.
                StyledButton {
                    chip: true
                    maximumWidth: body.width
                    text: qsTr("Save a report to share")
                    iconName: "save"
                    onClicked: {
                        var path = app.exportSharedReport("")
                        if (path.length > 0)
                            app.openLocalFolder(path)
                    }
                }
            }
        }
    }

    // NOVA pairing (NOVA builds: the testing builds), on a card of its own,
    // its actions in rows that wrap.
    Eyebrow {
        visible: novaCard.visible
        width: panel.width
        topPadding: Theme.space6
        bottomPadding: Theme.space2
        text: qsTr("NOVA")
    }
    Plate {
        id: novaCard
        visible: panel.hasNova && nova.built
        width: panel.width
        height: novaFlow.height + 2 * Theme.cardPadding

        Flow {
            id: novaFlow
            x: Theme.cardPadding
            y: Theme.cardPadding
            width: parent.width - 2 * Theme.cardPadding
            spacing: Theme.space2
            // Until NOVA-HEN publishes a release this build pins, the dialog asks for the file.
            StyledButton {
                visible: !panel.novaPaired
                chip: true
                maximumWidth: novaFlow.width
                enabled: !nova.busy && nova.setupAvailable(panel.ps5)
                text: qsTr("Connect NOVA…") + "  ·  " + qsTr("Experimental")
                iconName: "link"
                onClicked: connectDialog.start("connect", panel.consoleId, panel.address, panel.ps5, panel.ftpPort)
            }
            StyledButton {
                visible: panel.novaPaired && panel.novaPort === 0
                chip: true
                maximumWidth: novaFlow.width
                enabled: !nova.busy && nova.setupAvailable(panel.ps5)
                text: qsTr("Reconnect NOVA")
                onClicked: nova.releasePinned(panel.ps5)
                           ? nova.reconnectNova(panel.consoleId, panel.address, panel.ps5)
                           : connectDialog.start("connect", panel.consoleId, panel.address, panel.ps5, panel.ftpPort)
            }
            StyledButton {
                visible: panel.novaPairable && !panel.novaPaired
                chip: true
                maximumWidth: novaFlow.width
                text: qsTr("Pair with NOVA…")
                iconName: "link"
                onClicked: pairDialog.start(panel.consoleId, panel.address, panel.novaPort)
            }
            StyledButton {
                visible: panel.novaPaired && panel.novaPort > 0
                chip: true
                maximumWidth: novaFlow.width
                enabled: !nova.busy
                text: qsTr("Check again")
                onClicked: nova.refresh(panel.consoleId, panel.address, panel.novaPort)
            }
            StyledButton {
                visible: panel.novaPaired
                chip: true
                maximumWidth: novaFlow.width
                enabled: !nova.busy
                danger: true
                text: qsTr("Forget the pairing")
                onClicked: nova.forget(panel.consoleId, panel.address)
            }
            StyledButton {
                visible: panel.novaPaired
                chip: true
                maximumWidth: novaFlow.width
                enabled: !nova.busy
                danger: true
                text: qsTr("Remove NOVA and forget devices…")
                onClicked: connectDialog.start("remove", panel.consoleId, panel.address, panel.ps5, panel.ftpPort)
            }
        }
    }

    NovaPairDialog { id: pairDialog }
    NovaConnectDialog { id: connectDialog }
}
