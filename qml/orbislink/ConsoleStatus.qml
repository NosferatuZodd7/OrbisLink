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
import QtQuick
import QtQuick.Layouts

Plate {
    id: panel

    readonly property bool hasStream: typeof stream !== "undefined" && stream !== null
    readonly property string address: app.consoleAddress
    // Remote Play's discovery is about this console only when its console is
    // the one in use (a session can be on another).
    readonly property bool discoveryHere: hasStream && stream.address === address
    // "ps4", "ps5" or "" while it is not known.
    readonly property string type: {
        for (var i = 0; i < app.consoles.length; ++i)
            if (app.consoles[i].address === address)
                return app.consoles[i].type
        return ""
    }
    readonly property bool ps5: type === "ps5"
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
    // The free space NOVA says, as its card below shows it: each disk's line there.
    readonly property var novaDisks: novaFunctions.item ? novaFunctions.item.lines : []
    readonly property bool novaReads: novaFunctions.item !== null && novaFunctions.item.session && nova.spaceState === "ready"
    readonly property bool novaReading: novaReads && novaFunctions.item.reading
    readonly property bool novaSpace: novaFunctions.item !== null && novaFunctions.item.hasNumbers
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
            return qsTr("answers")
        if (state === "checking")
            return qsTr("checking…")
        if (state === "unavailable")
            return qsTr("does not answer")
        if (state === "not-applicable")
            return qsTr("not running")
        return qsTr("not asked yet")
    }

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
            out.push({ label: qsTr("Provider"), state: "",
                       value: provider.name + (provider.version.length > 0 ? " " + provider.version : ""),
                       note: providerNote(provider) })
        }
        if (found === 0)
            out.push({ label: qsTr("Provider"), state: "",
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
        out.push({ label: qsTr("Running"), state: "",
                   value: running.length > 0 ? (runningId.length > 0 ? running + "  ·  " + runningId : running)
                        : discoveryHere && stream.consoleState === "ready" ? qsTr("nothing (home screen)")
                        : qsTr("not known: only Remote Play's search says it"),
                   note: "" })
        // FTP: its port, its server and the jailbreak behind it.
        var ftpUp = app.ftpState === "available"
        out.push({ label: qsTr("FTP"), state: app.ftpState,
                   value: ftpUp && details.ftpPort > 0 ? qsTr("answers on port %1").arg(details.ftpPort)
                                                       : stateWord(app.ftpState),
                   note: ftpUp ? "" : app.ftpHint })
        if (ftpUp) {
            var server = details.ftpServer.length > 0
                ? details.ftpServer + (details.ftpServerVersion.length > 0 ? " " + details.ftpServerVersion : "")
                : details.ftpGreeting.length > 0 ? qsTr("not named in its greeting") : qsTr("no greeting")
            out.push({ label: qsTr("FTP server"), state: "", value: server, note: details.ftpGreeting, mono: true })
        }
        var hen = app.jailbreaks[address] || ""
        var henVersion = app.henVersions[address] || ""
        out.push({ label: qsTr("Jailbreak"), state: "",
                   value: hen.length === 0 ? (ftpUp ? qsTr("not looked at yet") : qsTr("not known: it is read through FTP"))
                        : hen === "HEN" ? qsTr("not known which")
                        : henVersion.length > 0 ? hen + " " + henVersion
                        : qsTr("%1 (its greeting gives no version)").arg(hen),
                   note: app.jailbreakNotes[address] || "" })
        // Free space: AVBL, where the server says it (NOVA's, when there is one, takes its place in the line itself:
        // these rows are made again whenever they change).
        var disks = details.freeSpace
        var free = []
        for (var i = 0; i < disks.length; ++i)
            free.push(qsTr("%1 free on %2").arg(sizeText(disks[i].bytes)).arg(disks[i].disk))
        out.push({ label: qsTr("Free space"), state: "", space: true,
                   value: free.length > 0 ? free.join("  ·  ")
                        : !ftpUp ? qsTr("not known: it is read through FTP")
                        : details.freeSpaceRefused ? qsTr("not available on this console: its FTP server does not say it (AVBL)")
                        : qsTr("not known yet: open a disk in Files"),
                   note: "" })
        // The installer.
        // The installer: the provider installs go through now.
        var via = details.installVia || {}
        out.push({ label: qsTr("Installer"), state: app.installerState,
                   value: app.installerState === "available"
                          ? (via.name ? qsTr("%1 · port %2").arg(via.name).arg(via.port)
                                      : qsTr("answers on port %1").arg(details.installerPort))
                          : stateWord(app.installerState),
                   note: app.installerState !== "available" ? app.installerHint
                         : details.providerChoice && details.providerChoice !== "auto"
                         ? qsTr("Chosen in this console's settings: only this provider is used.") : "" })
        if (ps5 && details.titanCore.length > 0)
            out.push({ label: qsTr("Titan Core"), state: "", value: details.titanCore, note: "" })
        // Where it is.
        var where = address
        if (discoveryHere && stream.hostId.length > 0)
            where += "  ·  " + qsTr("host-id %1").arg(stream.hostId)
        out.push({ label: qsTr("Address"), state: "", value: where, note: "" })
        return out
    }

    visible: address.length > 0
    Layout.fillWidth: true
    implicitHeight: body.implicitHeight + 28
    radius: Theme.radiusSmall
    sunken: true

    // Plain positioners, not layouts: Qt 6.4's layout engine crashed
    // rearranging nested layouts made by a Repeater when the window was
    // narrow (QQuickGridLayoutBase::rearrange), with this panel only.
    Column {
        id: body
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.verticalCenter: parent.verticalCenter
        anchors.leftMargin: 18
        anchors.rightMargin: 16
        spacing: 6

        Eyebrow {
            width: body.width
            text: qsTr("Status of the console in use")
        }
        Text {
            textFormat: Text.PlainText
            width: body.width
            bottomPadding: 4
            wrapMode: Text.WordWrap
            text: qsTr("What its services said, read-only. A console has no common place to ask for more.")
            color: Theme.textSecondary
            font.pixelSize: Theme.fontSmall
        }

        Repeater {
            model: panel.rows

            delegate: Item {
                id: line
                required property var modelData
                readonly property bool space: modelData.space === true
                readonly property bool byNova: space && panel.novaSpace
                width: body.width
                height: Math.max(labelText.implicitHeight, values.height)

                // The state's dot, for the services; none for the facts.
                Rectangle {
                    x: 0
                    y: 5
                    width: 7
                    height: 7
                    radius: 3.5
                    color: line.modelData.state.length > 0 ? Theme.stateColor(line.modelData.state) : "transparent"
                }
                Text {
                    id: labelText
                    textFormat: Text.PlainText
                    x: 17
                    width: 110
                    text: line.modelData.label
                    color: Theme.textSecondary
                    font.pixelSize: Theme.fontSmall
                    elide: Text.ElideRight
                }
                Column {
                    id: values
                    x: 137
                    width: Math.max(0, line.width - x)
                    spacing: 1
                    // What the console's services said (its FTP greeting, a game's
                    // name): never read as rich text, which could load a remote picture.
                    Text {
                        readonly property Item first: panel.novaDisks[0] || null
                        width: values.width
                        wrapMode: Text.Wrap
                        textFormat: Text.PlainText
                        text: line.byNova && first ? first.sentence || first.label + ": " + first.value
                            : line.space && panel.novaReading ? qsTr("Reading…") : line.modelData.value
                        color: Theme.text
                        font.pixelSize: Theme.fontSmall
                    }
                    // NOVA's other disks, a line each: a number that moves never wraps
                    // another's, and one that comes or goes opens and closes its own.
                    Repeater {
                        model: line.space ? Math.max(0, panel.novaDisks.length - 1) : 0
                        delegate: Text {
                            objectName: "novaStatusDisk"
                            required property int index
                            readonly property Item disk: panel.novaDisks[index + 1] || null
                            property real shown: disk && disk.hasNumber ? 1 : 0
                            Behavior on shown {
                                enabled: novaFunctions.item !== null && novaFunctions.item.motion
                                NumberAnimation { duration: Theme.normal; easing.type: Theme.easeOut }
                            }
                            visible: shown > 0
                            opacity: shown
                            clip: shown < 1
                            width: values.width
                            height: implicitHeight * shown
                            wrapMode: Text.Wrap
                            textFormat: Text.PlainText
                            text: disk ? disk.sentence : ""
                            color: Theme.text
                            font.pixelSize: Theme.fontSmall
                        }
                    }
                    Text {
                        width: values.width
                        visible: text.length > 0
                        wrapMode: Text.Wrap
                        textFormat: Text.PlainText
                        // Its height is there while NOVA is read, its words with a number.
                        text: line.byNova ? qsTr("Said by NOVA")
                            : line.space && panel.novaReads ? " " : line.modelData.note
                        color: Theme.textSecondary
                        font.family: line.modelData.mono === true ? Theme.fontMono : Theme.fontSans
                        font.pixelSize: 11
                    }
                }
            }
        }

        // Health and safety: what the activator leaves open on the network,
        // from its own settings, read only and only when asked.
        Eyebrow {
            width: body.width
            topPadding: 8
            text: qsTr("Health and safety")
        }
        // What this app's own firmware table says, with no network: shown at once.
        Column {
            id: adviceBlock
            readonly property var advice: { app.consoleFirmware; app.jailbreaks; app.ftpState; panel.address
                                            return app.firmwareAdvice() }
            width: body.width
            spacing: 3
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
                color: Theme.text
                font.pixelSize: Theme.fontSmall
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
                color: Theme.light ? Qt.darker(Theme.warn, 1.3) : Theme.warn
                font.pixelSize: Theme.fontSmall
                font.weight: Font.Medium
            }
        }
        Text {
            textFormat: Text.PlainText
            width: body.width
            wrapMode: Text.WordWrap
            text: app.consoleEnvBuilt
                  ? qsTr("Reads the activator's settings over FTP, without changing them, and lists the services "
                         + "it leaves open on your network; on a PS5 it also asks ShadowMountPlus's API for its "
                         + "version. None of them was found to ask who connects.")
                  : qsTr("Reads the activator's settings over FTP, without changing them, and lists the services "
                         + "it leaves open on your network. None of them was found to ask who connects.")
            color: Theme.textSecondary
            font.pixelSize: Theme.fontSmall
        }
        Item {
            id: safetyBlock
            readonly property var safety: app.consoleSafety.address === panel.address ? app.consoleSafety : ({})
            width: body.width
            height: safetyColumn.implicitHeight
            Column {
                id: safetyColumn
                width: parent.width
                spacing: 3
                Text {
                    width: parent.width
                    visible: safetyBlock.safety.state === "done" || safetyBlock.safety.state === "reading"
                    wrapMode: Text.WordWrap
                    textFormat: Text.PlainText
                    text: safetyBlock.safety.state === "reading" ? qsTr("Reading its settings…")
                          : qsTr("Activator: %1").arg((safetyBlock.safety.activator || "")
                                + ((safetyBlock.safety.version || "").length > 0 ? " " + safetyBlock.safety.version
                                                                                : " (" + qsTr("version not known") + ")"))
                    color: Theme.text
                    font.pixelSize: Theme.fontSmall
                }
                Text {
                    textFormat: Text.PlainText
                    width: parent.width
                    visible: (safetyBlock.safety.warnings || 0) > 0
                    wrapMode: Text.WordWrap
                    Accessible.role: Accessible.AlertMessage
                    Accessible.name: text
                    text: qsTr("Warning: %n service(s) below give anyone on your network a shell, a debugger or "
                               + "control of the console, with no password. Use the console only on a network you "
                               + "trust, and turn off the ones you can in their settings when you do not use them.", "",
                               safetyBlock.safety.warnings || 0)
                    color: Theme.light ? Qt.darker(Theme.error, 1.3) : Theme.error
                    font.pixelSize: Theme.fontSmall
                    font.weight: Font.Medium
                }
                Text {
                    width: parent.width
                    visible: (safetyBlock.safety.note || "").length > 0
                    wrapMode: Text.WordWrap
                    textFormat: Text.PlainText
                    text: safetyBlock.safety.note || ""
                    color: Theme.textSecondary
                    font.pixelSize: 11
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
                        color: modelData.warn ? (Theme.light ? Qt.darker(Theme.error, 1.3) : Theme.error)
                             : modelData.caution ? (Theme.light ? Qt.darker(Theme.warn, 1.3) : Theme.warn)
                             : modelData.enabled ? Theme.text : Theme.textSecondary
                        font.pixelSize: 11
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
                    color: Theme.text
                    font.pixelSize: 11
                }
                // Its controls are on its own page (builds with it).
                StyledButton {
                    visible: !!safetyBlock.safety.shadowMount && typeof shadowMount !== "undefined"
                             && shadowMount !== null
                    chip: true
                    iconName: "hard-drive"
                    text: qsTr("Open ShadowMountPlus")
                    // The page is under the settings window: out of its way.
                    onClicked: {
                        if (typeof settingsDialog !== "undefined")
                            settingsDialog.close()
                        window.goTo("shadowmount")
                    }
                }
                Text {
                    textFormat: Text.PlainText
                    width: parent.width
                    visible: !!safetyBlock.safety.shadowMount && safetyBlock.safety.shadowMount.lan === true
                    wrapMode: Text.WordWrap
                    Accessible.role: Accessible.AlertMessage
                    Accessible.name: text
                    text: qsTr("ShadowMountPlus's API answers any device on your network without a password, and web "
                               + "pages opened on those devices can use it too. It can move, uninstall and delete "
                               + "games. Use it only on a network you trust, and turn LAN access off in its settings "
                               + "when you don't need it.")
                    color: Theme.light ? Qt.darker(Theme.error, 1.3) : Theme.error
                    font.pixelSize: 11
                    font.weight: Font.Medium
                }
            }
        }
        Row {
            spacing: 8
            topPadding: 2
            StyledButton {
                text: qsTr("Check its settings")
                iconName: "shield-check"
                enabled: app.consoleSafety.state !== "reading"
                onClicked: app.checkConsoleSafety()
            }
            // Opt-in: written only when asked, with what identifies anyone taken out.
            StyledButton {
                text: qsTr("Save a report to share")
                iconName: "save"
                onClicked: {
                    var path = app.exportSharedReport("")
                    if (path.length > 0)
                        app.openLocalFolder(path)
                }
            }
        }

        // NOVA's free space and notices, once paired.
        Eyebrow {
            width: body.width
            topPadding: 8
            visible: novaFunctions.active
            text: qsTr("NOVA")
        }
        Loader {
            id: novaFunctions
            active: panel.hasNova && nova.built && panel.novaPaired
            visible: active
            width: body.width
            sourceComponent: NovaFunctions {
                consoleId: panel.consoleId
                address: panel.address
                port: panel.novaPort
                ps4: panel.type === "ps4"
                onPairAgain: pairDialog.startForNotices(consoleId, address, port)
                onLoadAgain: connectDialog.start("notices", consoleId, address, panel.ps5, panel.ftpPort)
            }
        }
        // NOVA pairing: plain positioners, as above. Its four buttons do not fit one line.
        Flow {
            width: body.width
            visible: panel.hasNova && nova.built
            spacing: 8
            topPadding: 4
            // Connect NOVA (experimental, NOVA builds: the testing builds), paired or
            // not, while no Bridge answers: one that does is paired with, not sent again.
            StyledButton {
                visible: panel.novaPort === 0
                enabled: !nova.busy && nova.setupAvailable(panel.ps5)
                text: qsTr("Connect NOVA…") + "  ·  " + qsTr("Experimental")
                iconName: "link"
                onClicked: connectDialog.start("connect", panel.consoleId, panel.address, panel.ps5, panel.ftpPort)
            }
            StyledButton {
                visible: panel.novaPaired && panel.novaPort === 0
                enabled: !nova.busy && nova.setupAvailable(panel.ps5)
                text: qsTr("Reconnect NOVA")
                // The last good file on this PC; with none, the dialog gets one.
                onClicked: nova.canReconnect(panel.consoleId, panel.address)
                           ? nova.reconnectNova(panel.consoleId, panel.address, panel.ftpPort)
                           : connectDialog.start("connect", panel.consoleId, panel.address, panel.ps5, panel.ftpPort)
            }
            StyledButton {
                visible: panel.novaPairable && !panel.novaPaired
                enabled: !nova.busy
                text: qsTr("Pair with NOVA…")
                iconName: "link"
                onClicked: pairDialog.start(panel.consoleId, panel.address, panel.novaPort)
            }
            StyledButton {
                visible: panel.novaPaired && panel.novaPort > 0
                enabled: !nova.busy
                text: qsTr("Check again")
                onClicked: nova.refresh(panel.consoleId, panel.address, panel.novaPort)
            }
            StyledButton {
                visible: panel.novaPaired
                enabled: !nova.busy
                danger: true
                text: qsTr("Forget the pairing")
                onClicked: nova.forget(panel.consoleId, panel.address)
            }
            StyledButton {
                visible: panel.novaPaired
                enabled: !nova.busy
                danger: true
                text: qsTr("Remove NOVA and forget devices…")
                onClicked: connectDialog.start("remove", panel.consoleId, panel.address, panel.ps5, panel.ftpPort)
            }
        }
        // How far Connect, Reconnect or Remove NOVA is; how it ended, a notice says.
        Row {
            objectName: "novaProgress"
            visible: panel.hasNova && nova.setupAddress.length > 0 && nova.setupAddress === panel.address
            width: body.width
            spacing: 8
            Spinner { size: 16 }
            Text {
                width: parent.width - 24
                wrapMode: Text.Wrap
                textFormat: Text.PlainText
                color: Theme.text
                font.pixelSize: Theme.fontSmall
                text: panel.hasNova ? nova.message : ""
            }
        }
    }

    NovaPairDialog { id: pairDialog }
    NovaConnectDialog {
        id: connectDialog
        onPairInstead: (port) => pairDialog.start(consoleId, address, port, notices)
    }
}
