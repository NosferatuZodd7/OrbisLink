// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The settings: a large sheet of glass with its own navigation on the left
// (the sections, then the update check and About) and the open section on
// the right, each setting on a quiet glass group with what it is on the
// left and its control on the right.
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic
import QtQuick.Layouts
import QtQuick.Dialogs

Dialog {
    id: dialog
    // The console in use is a PS5: the FTP port being edited is its own.
    property bool consoleIsPs5: false
    modal: true
    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(parent ? parent.width - 60 : 980, 980)
    height: Math.min(parent ? parent.height - 60 : 700, 720)
    padding: 0

    // A nearly opaque modal: with the panels' transparency, what is behind
    // would show through the box, and a box asking for a decision must not
    // be a window.
    Overlay.modal: Rectangle { color: Theme.scrim }

    // A large sheet of glass floating over the window: nearly opaque, lit
    // along its upper edge, with a sheen from the top and a soft shadow.
    background: Plate {
        level: "secondary"
        radius: Theme.radiusDialog
        color: Theme.dialogFill
        border.color: Theme.light ? Qt.rgba(1, 1, 1, 1) : Theme.glassEdge
    }

    // It fades in and settles, without bouncing.
    enter: Transition {
        NumberAnimation { property: "opacity"; from: 0; to: 1; duration: Theme.normal; easing.type: Theme.easeOut }
        NumberAnimation { property: "scale"; from: 0.98; to: 1; duration: Theme.normal; easing.type: Theme.easeOut }
    }
    exit: Transition {
        NumberAnimation { property: "opacity"; from: 1; to: 0; duration: Theme.fast; easing.type: Theme.easeOut }
    }

    // The section shown on the right: 0 Consoles, 1 Account IDs, 2 Console in
    // use, 3 Remote Play, 4 Personalisation, 5 General, 6 Storage, 7 About.
    property int section: 0

    // While a Remote Play session runs on the console in use, its IP stays
    // as it is: changing it would point FTP and the installer somewhere else
    // while the picture still comes from this console. (A session on another
    // console does not hold this one.)
    readonly property bool sessionActive: window.inSession(app.consoleAddress)

    property var values: ({})
    // Sending a registration to OrbisLinkTV is built in (it needs OpenSSL).
    readonly property bool canTransfer: typeof transfer !== "undefined" && transfer !== null

    // The first-run wizard lives in Main.qml; from here we only ask for it
    // to appear again.
    signal openWizard()

    function resolutionToIndex(resolution) {
        var order = [1080, 720, 540, 360]
        var i = order.indexOf(resolution)
        return i >= 0 ? i : 1
    }

    function languageToIndex(language) {
        return language === "pt_PT" || language === "pt" ? 1 : 0
    }

    // Automatic address check: "idle", "checking", "ok",
    // "partial" (only one of the services answers) or "fail".
    property string probeState: "idle"
    property string probeDetail: ""
    property bool probeFtpOk: false
    property bool probeInstallerOk: false
    // Where FTP answered when it was not on the typed port (0 otherwise).
    property int probeOtherFtpPort: 0

    readonly property color probeColor: probeState === "ok" ? Theme.ok
        : probeState === "partial" ? Theme.warn
        : probeState === "fail" ? Theme.error
        : probeState === "checking" ? Theme.warn
        : Theme.textMuted

    readonly property string probeText: {
        if (probeState === "checking")
            return qsTr("Checking %1…").arg(addressField.text.trim())
        if (probeState === "ok")
            return probeDetail.length > 0
                ? qsTr("Console found — the installer and FTP both answer (%1).").arg(probeDetail)
                : qsTr("Console found — the installer and FTP both answer.")
        if (probeState === "partial") {
            if (probeInstallerOk)
                return qsTr("The remote installer answers, FTP does not. Check that the "
                            + "console's FTP server is running.")
            // How to turn one on is only known for the console in use.
            return qsTr("FTP answers, the remote installer does not.")
                + (addressField.text.trim() === app.consoleAddress ? "\n" + app.installerWays : "")
        }
        if (probeState === "fail")
            return qsTr("No answer from %1. Check the IP, and that the console is on and on the "
                        + "same network.").arg(addressField.text.trim())
        return qsTr("Type the console's IP address — it is checked on its own.")
    }

    // Only worth connecting when the address is complete: a full IPv4
    // (otherwise "192.0.2." would be checked on every key) or a host name.
    function addressLooksComplete(text) {
        var value = (text || "").trim()
        if (value.length === 0)
            return false
        if (/^[0-9.]+$/.test(value)) {
            var parts = value.match(/^(\d{1,3})\.(\d{1,3})\.(\d{1,3})\.(\d{1,3})$/)
            if (!parts)
                return false
            for (var i = 1; i <= 4; ++i) {
                if (parseInt(parts[i], 10) > 255)
                    return false
            }
            return true
        }
        return /^[A-Za-z0-9][A-Za-z0-9._-]*$/.test(value)
    }

    function scheduleProbe() {
        probeOtherFtpPort = 0
        if (!addressLooksComplete(addressField.text)) {
            probeState = "idle"
            probeDetail = ""
            probeTimer.stop()
            return
        }
        probeState = "checking"
        probeTimer.restart()
    }

    Timer {
        id: probeTimer
        // Waits for typing to stop before going to the network.
        interval: 600
        repeat: false
        onTriggered: app.probeConsole(addressField.text.trim(), dialog.typedFtpPort(),
            parseInt(installerPortField.text) || 12800, dialog.consoleIsPs5)
    }

    function typedFtpPort() {
        return parseInt(ftpPortField.text) || (dialog.consoleIsPs5 ? 1337 : 2121)
    }

    Connections {
        target: app
        function onConsoleProbed(address, ftpOk, installerOk, detail, ftpPort) {
            // A reply for an address that is no longer the typed one does not count.
            if (address !== addressField.text.trim())
                return
            dialog.probeFtpOk = ftpOk
            dialog.probeInstallerOk = installerOk
            dialog.probeDetail = detail
            dialog.probeOtherFtpPort = ftpOk && ftpPort > 0 && ftpPort !== dialog.typedFtpPort() ? ftpPort : 0
            dialog.probeState = (ftpOk && installerOk) ? "ok"
                : (ftpOk || installerOk) ? "partial" : "fail"
        }
    }

    onOpened: scheduleProbe()

    function loadValues() {
        values = app.settingsMap()
        nameField.text = values.consoleName
        addressField.text = values.consoleAddress
        ftpPortField.text = values.ftpPort
        consoleIsPs5 = values.consoleIsPs5 === true
        installerPortField.text = values.installerPort
        httpPortField.text = values.httpPort
        restrictBox.checked = values.restrictToConsoleIp
        modeBox.currentIndex = values.defaultMode
        resolutionBox.currentIndex = resolutionToIndex(values.streamResolution)
        fpsBox.currentIndex = values.streamFps === 30 ? 1 : 0
        bitrateField.text = values.streamBitrateKbps > 0 ? String(values.streamBitrateKbps) : ""
        hardwareBox.checked = values.streamHardwareDecode
        fullscreenBox.checked = values.streamFullscreenOnConnect
        rumbleBox.checked = values.streamRumble
        triggersBox.checked = values.streamTriggerEffects
        hapticsBox.checked = values.streamHaptics
        touchpadBox.checked = values.streamTouchpadFromMouse
        capturesFolderField.text = values.streamCapturesFolder || ""
        pcNameField.text = values.pcName || "OrbisLink PC"
        languageBox.currentIndex = languageToIndex(values.language)
        uploadDirField.text = values.ftpUploadDirectory
        existsBox.checked = values.checkAlreadyInstalled
        installAfterBox.checked = values.installAfterUpload
        updatesBox.checked = values.checkForUpdates
        updateRepoField.text = values.updateRepository
        updateChannelBox.currentIndex = values.updateChannel === "testing" ? 1 : 0
        deleteAfterBox.checked = values.deleteFromConsoleAfterInstall
        keepConvertedBox.checked = values.keepConvertedPackages === true
        autoSaveBackupBox.checked = values.autoSaveBackup === true
        advancedBox.checked = values.ftpAdvancedMode
        debugBox.checked = values.debugLogging
        siblingTipBox.checked = app.showSiblingTip
    }

    // Switching, editing or removing consoles in the list changes which one
    // is in use: its fields follow, so saving never writes one console's
    // values over another's.
    Connections {
        target: app
        function onSettingsChanged() {
            if (!dialog.visible)
                return
            var fresh = app.settingsMap()
            if (fresh.consoleAddress === dialog.values.consoleAddress
                    && fresh.consoleName === dialog.values.consoleName)
                return
            dialog.values.consoleName = fresh.consoleName
            dialog.values.consoleAddress = fresh.consoleAddress
            nameField.text = fresh.consoleName
            addressField.text = fresh.consoleAddress
            ftpPortField.text = fresh.ftpPort
            installerPortField.text = fresh.installerPort
            dialog.consoleIsPs5 = fresh.consoleIsPs5 === true
        }
    }

    function save() {
        app.applySettings({
            "consoleName": nameField.text,
            "consoleAddress": addressField.text,
            "ftpPort": parseInt(ftpPortField.text) || (dialog.consoleIsPs5 ? 1337 : 2121),
            "installerPort": parseInt(installerPortField.text) || 12800,
            "httpPort": parseInt(httpPortField.text) || 8765,
            "restrictToConsoleIp": restrictBox.checked,
            "defaultMode": modeBox.currentIndex,
            "ftpUploadDirectory": uploadDirField.text,
            "checkAlreadyInstalled": existsBox.checked,
            "installAfterUpload": installAfterBox.checked,
            "checkForUpdates": updatesBox.checked,
            "updateRepository": updateRepoField.text.trim(),
            "updateChannel": updateChannelBox.currentIndex === 1 ? "testing" : "stable",
            "deleteFromConsoleAfterInstall": deleteAfterBox.checked,
            "keepConvertedPackages": keepConvertedBox.checked,
            "autoSaveBackup": autoSaveBackupBox.checked,
            "ftpAdvancedMode": advancedBox.checked,
            "debugLogging": debugBox.checked,
            "streamResolution": [1080, 720, 540, 360][resolutionBox.currentIndex],
            "streamFps": fpsBox.currentIndex === 1 ? 30 : 60,
            "streamBitrateKbps": parseInt(bitrateField.text) || 0,
            "streamHardwareDecode": hardwareBox.checked,
            "streamFullscreenOnConnect": fullscreenBox.checked,
            "streamRumble": rumbleBox.checked,
            "streamTriggerEffects": triggersBox.checked,
            "streamHaptics": hapticsBox.checked,
            "streamTouchpadFromMouse": touchpadBox.checked,
            "streamCapturesFolder": capturesFolderField.text.trim(),
            "pcName": pcNameField.text.trim(),
            "language": ["en", "pt_PT"][languageBox.currentIndex]
        })
        close()
    }

    // Save first: otherwise the old repository would be checked, not the one
    // typed in the field. Only these three values, and without closing: the
    // result shows up in the dialog, and whoever pressed wants to see it.
    function checkUpdatesNow() {
        if (app.updateState === "checking" || app.updateState === "downloading")
            return
        app.saveUpdateSettings(updatesBox.checked, updateRepoField.text.trim(),
                               updateChannelBox.currentIndex === 1 ? "testing" : "stable")
        app.checkForUpdatesNow(false)
    }

    // ── The pieces every page is made of.

    // One page of the settings: its head (eyebrow, bold title, what the page
    // is for) and its groups, scrolling on its own.
    component SettingsPage: ScrollView {
        id: page
        property string eyebrow: ""
        property string title: ""
        property string subtitle: ""
        default property alias content: pageColumn.data
        clip: true
        contentWidth: availableWidth
        // Told outright, top and bottom margins included: worked out on its
        // own, the height could come out short and the end of a page would
        // be out of reach.
        contentHeight: pageColumn.implicitHeight + 56
        ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
        // A slim glass rail, inside the dialog's rounded shape: it starts
        // under the round close button and stops short of the bottom corner,
        // instead of running into both. In sight whenever there is more
        // below, not only while scrolling.
        ScrollBar.vertical: ScrollBar {
            id: rail
            parent: page
            x: page.width - width - 8
            y: 76
            height: Math.max(0, page.height - 76 - 24)
            policy: page.contentHeight > page.height ? ScrollBar.AlwaysOn : ScrollBar.AsNeeded
            padding: 0
            contentItem: Rectangle {
                implicitWidth: rail.hovered || rail.pressed ? 6 : 4
                radius: width / 2
                // Nothing to scroll: no rail.
                opacity: rail.size < 1.0 && (rail.policy === ScrollBar.AlwaysOn || rail.active) ? 1 : 0
                Behavior on opacity { NumberAnimation { duration: Theme.fast } }
                color: Theme.alpha(Theme.ink, rail.pressed ? 0.45 : rail.hovered ? 0.32 : 0.20)
                Behavior on implicitWidth { NumberAnimation { duration: Theme.fast } }
            }
            background: Item {}
        }

        ColumnLayout {
            id: pageColumn
            x: 36
            y: 28
            // Never narrower than a row needs: a page not shown yet can be
            // laid out at almost no width, where its wrapped words grow taller
            // with every pass and the layouts never settle (a polish loop).
            // While something keeps redrawing the window — the live dot of a
            // Remote Play session — the dialog then never finished opening.
            width: Math.max(page.availableWidth - 72, 320)
            spacing: 12

            PageHeader {
                visible: page.title.length > 0
                // Room on the right for the dialog's round close button.
                Layout.rightMargin: 40
                Layout.bottomMargin: 8
                eyebrow: page.eyebrow
                title: page.title
                subtitle: page.subtitle
            }
        }
    }

    // A few related settings on one quiet pane of glass, a hairline between each.
    component SettingsGroup: Plate {
        default property alias content: groupColumn.data
        Layout.fillWidth: true
        implicitHeight: groupColumn.implicitHeight + 8
        ColumnLayout {
            id: groupColumn
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.topMargin: 4
            anchors.leftMargin: 20
            anchors.rightMargin: 20
            spacing: 0
        }
    }

    // The label over a group, in champagne small capitals.
    component GroupTitle: Eyebrow {
        Layout.fillWidth: true
        Layout.topMargin: 12
        Layout.leftMargin: 4
    }

    // One setting: what it is and what it does on the left, its control on
    // the right. The hairline above it is left out on the first row, which
    // sits at the top of its group.
    component SettingRow: Item {
        id: setting
        property string label: ""
        property string description: ""
        property color labelColor: Theme.text
        // The control's column; 0 lets it take what it needs.
        property int controlWidth: 280
        // Indented under the setting it depends on.
        property int indent: 0
        // A click on the words does what a click on the control does.
        signal labelClicked()
        property bool labelClickable: false
        default property alias control: slot.data

        Layout.fillWidth: true
        implicitHeight: Math.max(words.implicitHeight, slot.implicitHeight) + 28

        Rectangle {
            visible: setting.y > 1
            width: parent.width
            height: 1
            color: Theme.glassEdge
        }

        RowLayout {
            id: settingLayout
            anchors.fill: parent
            anchors.topMargin: 14
            anchors.bottomMargin: 14
            anchors.leftMargin: setting.indent
            spacing: 24

            ColumnLayout {
                id: words
                Layout.fillWidth: true
                Layout.alignment: Qt.AlignVCenter
                spacing: 3
                Text {
                    textFormat: Text.PlainText
                    Layout.fillWidth: true
                    visible: text.length > 0
                    text: setting.label
                    color: setting.enabled ? setting.labelColor : Theme.textSecondary
                    font.pixelSize: Theme.fontBody
                    font.weight: Font.Medium
                    wrapMode: Text.WordWrap
                }
                Text {
                    textFormat: Text.PlainText
                    Layout.fillWidth: true
                    visible: text.length > 0
                    text: setting.description
                    color: Theme.textSecondary
                    font.pixelSize: Theme.fontSmall
                    lineHeight: 1.15
                    wrapMode: Text.WordWrap
                }
            }

            RowLayout {
                id: slot
                Layout.alignment: Qt.AlignVCenter | Qt.AlignRight
                // A layout fills by default when a child does: told not to,
                // so every control's column keeps its width and they line up.
                Layout.fillWidth: false
                Layout.preferredWidth: setting.controlWidth > 0 ? setting.controlWidth : -1
                spacing: 8
            }
        }

        // Over the words only: the control takes its own clicks.
        MouseArea {
            x: settingLayout.x + words.x
            y: settingLayout.y + words.y
            width: words.width
            height: words.height
            visible: setting.labelClickable
            enabled: setting.enabled
            cursorShape: Qt.PointingHandCursor
            onClicked: setting.labelClicked()
        }
    }

    // An on/off setting: the words on the left, the switch on the right.
    component SwitchRow: SettingRow {
        id: switchRow
        property alias checked: toggle.checked
        controlWidth: 0
        labelClickable: true
        onLabelClicked: toggle.toggle()
        StyledCheck {
            id: toggle
            Layout.fillWidth: false
            Layout.alignment: Qt.AlignRight | Qt.AlignVCenter
            Accessible.name: switchRow.label
        }
    }

    // One entry of the sidebar, as in the window's navigation: the open one
    // sits on a pill of brighter glass, the others brighten under the mouse.
    component RailItem: Item {
        id: railItem
        property string iconName: ""
        property string text: ""
        property bool selected: false
        property bool spinning: false
        signal clicked()

        width: parent ? parent.width : 0
        implicitHeight: 40
        Accessible.role: Accessible.Button
        Accessible.name: text

        Rectangle {
            anchors.fill: parent
            radius: height / 2
            color: railItem.selected ? (Theme.light ? Qt.rgba(1, 1, 1, 0.92) : Qt.rgba(1, 1, 1, 0.14))
                 : railMouse.containsMouse ? (Theme.light ? Qt.rgba(1, 1, 1, 0.50) : Qt.rgba(1, 1, 1, 0.06))
                 : "transparent"
            border.width: railItem.selected ? 1 : 0
            border.color: Theme.light ? Qt.rgba(1, 1, 1, 1) : Qt.rgba(1, 1, 1, Theme.glassBorder + 0.06)
            Behavior on color { ColorAnimation { duration: Theme.fast } }
            // The sheen on the lit pill.
            Rectangle {
                visible: railItem.selected
                anchors.fill: parent
                anchors.margins: 1
                radius: height / 2
                gradient: Gradient {
                    GradientStop { position: 0.0; color: Qt.rgba(1, 1, 1, Theme.light ? 0.6 : 0.12) }
                    GradientStop { position: 0.6; color: Qt.rgba(1, 1, 1, 0) }
                }
            }
        }
        Icon {
            id: railGlyph
            x: 14
            anchors.verticalCenter: parent.verticalCenter
            name: railItem.iconName
            size: 18
            spinning: railItem.spinning
            color: railItem.selected || railItem.spinning ? Theme.ink
                 : railMouse.containsMouse ? Theme.text : Theme.textSecondary
        }
        Text {
            textFormat: Text.PlainText
            anchors.left: railGlyph.right
            anchors.leftMargin: 12
            anchors.right: parent.right
            anchors.rightMargin: 12
            anchors.verticalCenter: parent.verticalCenter
            text: railItem.text
            color: railItem.selected ? Theme.ink : Theme.text
            font.pixelSize: Theme.fontBody
            font.weight: railItem.selected ? Font.DemiBold : Font.Medium
            elide: Text.ElideRight
        }
        MouseArea {
            id: railMouse
            anchors.fill: parent
            hoverEnabled: true
            cursorShape: Qt.PointingHandCursor
            onClicked: railItem.clicked()
        }
    }

    // A field for a number or an address: in the mono, as every technical
    // value in the app.
    component MonoField: StyledField {
        font.family: Theme.fontMono
        font.pixelSize: 13
    }

    contentItem: RowLayout {
        spacing: 0

        // ── The sidebar: the sections of the settings, on a pane of glass
        // inset in the sheet, on the left.
        Plate {
            Layout.fillHeight: true
            Layout.preferredWidth: 248
            Layout.topMargin: 10
            Layout.bottomMargin: 10
            Layout.leftMargin: 10
            radius: Theme.radiusDialog - 8
            color: Theme.light ? Qt.rgba(1, 1, 1, 0.42) : Qt.rgba(1, 1, 1, 0.045)

            ColumnLayout {
                anchors.fill: parent
                anchors.topMargin: 20
                anchors.bottomMargin: 12
                anchors.leftMargin: 10
                anchors.rightMargin: 10
                spacing: 0

                // The dialog's own head, at the top of the sidebar.
                ColumnLayout {
                    Layout.fillWidth: true
                    Layout.leftMargin: 10
                    Layout.bottomMargin: 18
                    spacing: 2
                    Eyebrow { text: qsTr("Preferences") }
                    Text {
                        textFormat: Text.PlainText
                        text: qsTr("Settings")
                        color: Theme.ink
                        font.pixelSize: 26
                        font.family: Theme.fontDisplay
                        font.weight: Font.Bold
                        font.letterSpacing: -0.3
                    }
                }

                Column {
                    Layout.fillWidth: true
                    spacing: 2

                    Repeater {
                        model: [
                            { icon: "monitor", label: qsTr("Consoles") },
                            { icon: "id-card", label: qsTr("Account IDs (PSN)") },
                            { icon: "server", label: qsTr("Console in use") },
                            { icon: "cast", label: qsTr("Remote Play") },
                            { icon: "sparkles", label: qsTr("Personalisation") },
                            { icon: "sliders", label: qsTr("General") },
                            { icon: "hard-drive", label: qsTr("Storage") }
                        ]

                        delegate: RailItem {
                            required property var modelData
                            required property int index
                            iconName: modelData.icon
                            text: modelData.label
                            selected: dialog.section === index
                            onClicked: dialog.section = index
                        }
                    }
                }

                Item { Layout.fillHeight: true }

                EngravedRule {
                    Layout.fillWidth: true
                    Layout.leftMargin: 8
                    Layout.rightMargin: 8
                    Layout.bottomMargin: 8
                    star: false
                }

                Column {
                    Layout.fillWidth: true
                    spacing: 2

                    // Not a section: looks for a new version straight away, on
                    // the repository and channel set under General, and says
                    // how it went.
                    RailItem {
                        readonly property bool busy: app.updateState === "checking"
                                                     || app.updateState === "downloading"
                        iconName: "refresh"
                        text: qsTr("Update check")
                        spinning: busy
                        onClicked: dialog.checkUpdatesNow()
                    }

                    // About OrbisLink: a section of its own, opened here like
                    // the others.
                    RailItem {
                        iconName: "info"
                        text: qsTr("About OrbisLink")
                        selected: dialog.section === 7
                        onClicked: dialog.section = 7
                    }
                }

                Text {
                    textFormat: Text.PlainText
                    Layout.fillWidth: true
                    Layout.topMargin: 6
                    leftPadding: 12
                    rightPadding: 4
                    visible: app.updateMessage.length > 0
                    wrapMode: Text.WordWrap
                    maximumLineCount: 3
                    elide: Text.ElideRight
                    text: app.updateMessage
                    color: app.updateState === "error" ? (Theme.light ? Qt.darker(Theme.error, 1.3) : Theme.error)
                         : app.updateState === "available" ? (Theme.light ? Qt.darker(Theme.ok, 1.3) : Theme.ok)
                         : Theme.textSecondary
                    font.pixelSize: Theme.fontCaption
                }
            }
        }

        // ── The open section, on the right, and the dialog's actions under it.
        ColumnLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 0

            Item {
                Layout.fillWidth: true
                Layout.fillHeight: true

                StackLayout {
                    anchors.fill: parent
                    currentIndex: dialog.section

                    SettingsPage {
                        ConsoleManager { Layout.fillWidth: true }
                    }

                    SettingsPage {
                        AccountManager { Layout.fillWidth: true }
                    }

                    SettingsPage {
                        eyebrow: qsTr("Connection")
                        title: qsTr("Console in use")
                        subtitle: qsTr("Where it is on the network, how packages reach it and the PC's "
                                       + "own HTTP server.")

                        GroupTitle { text: qsTr("Address") }
                        SettingsGroup {
                            SettingRow {
                                label: qsTr("Name")
                                StyledField { id: nameField; Layout.fillWidth: true }
                            }
                            SettingRow {
                                label: qsTr("IP address")
                                MonoField {
                                    id: addressField
                                    Layout.fillWidth: true
                                    enabled: !dialog.sessionActive
                                    ToolTip.visible: dialog.sessionActive && addressHover.hovered
                                    ToolTip.text: qsTr("End the Remote Play session first: it is running on "
                                                       + "the console in use.")
                                    HoverHandler { id: addressHover }
                                    placeholderText: "192.0.2.42"
                                    onTextChanged: dialog.scheduleProbe()
                                }
                            }
                            SettingRow {
                                // The port is the console in use's: a PS5 with etaHEN uses another.
                                label: dialog.consoleIsPs5 ? qsTr("FTP port (PS5)") : qsTr("FTP port")
                                controlWidth: 140
                                MonoField {
                                    id: ftpPortField
                                    Layout.fillWidth: true
                                    onTextChanged: dialog.scheduleProbe()
                                }
                            }
                            SettingRow {
                                label: qsTr("Installer port")
                                description: qsTr("nexHEN on a PS5: 9090")
                                controlWidth: 140
                                MonoField {
                                    id: installerPortField
                                    Layout.fillWidth: true
                                    onTextChanged: dialog.scheduleProbe()
                                }
                            }
                            SettingRow {
                                label: qsTr("Files at the same time")
                                description: filesAtOnce.note
                                controlWidth: 140
                                FilesAtOnceCombo { id: filesAtOnce; Layout.fillWidth: true }
                            }

                            // Result of the automatic check, with no button at all.
                            Item {
                                id: probeRow
                                Layout.fillWidth: true
                                implicitHeight: probeColumn.implicitHeight + 28
                                Rectangle { width: parent.width; height: 1; color: Theme.glassEdge }

                                ColumnLayout {
                                    id: probeColumn
                                    anchors.left: parent.left
                                    anchors.right: parent.right
                                    anchors.verticalCenter: parent.verticalCenter
                                    spacing: 10

                                    RowLayout {
                                        Layout.fillWidth: true
                                        spacing: 10

                                        Item {
                                            implicitWidth: 14
                                            implicitHeight: 14
                                            Rectangle {
                                                anchors.centerIn: parent
                                                width: 8
                                                height: 8
                                                radius: 4
                                                color: dialog.probeColor
                                                SequentialAnimation on opacity {
                                                    running: dialog.probeState === "checking"
                                                    loops: Animation.Infinite
                                                    alwaysRunToEnd: true
                                                    NumberAnimation { to: 0.25; duration: 480; easing.type: Easing.InOutQuad }
                                                    NumberAnimation { to: 1.0; duration: 480; easing.type: Easing.InOutQuad }
                                                }
                                                onVisibleChanged: if (!visible) opacity = 1.0
                                            }
                                            Rectangle {
                                                anchors.centerIn: parent
                                                width: 14
                                                height: 14
                                                radius: 7
                                                color: "transparent"
                                                border.width: 1
                                                border.color: dialog.probeColor
                                                opacity: dialog.probeState === "ok" ? 0.45 : 0.0
                                                Behavior on opacity { NumberAnimation { duration: 180 } }
                                            }
                                        }

                                        Text {
                                            textFormat: Text.PlainText
                                            objectName: "probeText"
                                            Layout.fillWidth: true
                                            text: dialog.probeText
                                            color: dialog.probeState === "idle" ? Theme.textSecondary
                                                 : Theme.light ? Qt.darker(dialog.probeColor, 1.3)
                                                 : dialog.probeColor
                                            font.pixelSize: Theme.fontSmall
                                            wrapMode: Text.WordWrap
                                        }
                                    }

                                    // FTP was found, but on another port than the one typed.
                                    RowLayout {
                                        Layout.fillWidth: true
                                        Layout.leftMargin: 24
                                        visible: dialog.probeOtherFtpPort > 0
                                        spacing: 10

                                        Text {
                                            textFormat: Text.PlainText
                                            Layout.fillWidth: true
                                            text: qsTr("FTP answers on port %1, not on %2.")
                                                .arg(dialog.probeOtherFtpPort).arg(dialog.typedFtpPort())
                                            color: Theme.textSecondary
                                            font.pixelSize: Theme.fontSmall
                                            wrapMode: Text.WordWrap
                                        }
                                        StyledButton {
                                            chip: true
                                            text: qsTr("Use port %1").arg(dialog.probeOtherFtpPort)
                                            onClicked: ftpPortField.text = String(dialog.probeOtherFtpPort)
                                        }
                                    }
                                }
                            }
                        }

                        GroupTitle { text: qsTr("Installation") }
                        SettingsGroup {
                            SettingRow {
                                label: qsTr("Default mode")
                                StyledCombo {
                                    id: modeBox
                                    Layout.fillWidth: true
                                    model: [qsTr("Direct install"), qsTr("FTP upload")]
                                }
                            }
                            SettingRow {
                                label: qsTr("FTP folder")
                                MonoField { id: uploadDirField; Layout.fillWidth: true }
                            }
                            SwitchRow {
                                id: existsBox
                                label: qsTr("Check whether the title is already on the console before installing")
                            }
                            SwitchRow {
                                id: installAfterBox
                                label: qsTr("Also install after sending over FTP")
                                description: qsTr("The file stays on the console and is installed right away from the "
                                                  + "PC — the remote installer only knows how to download over HTTP.")
                            }
                            SwitchRow {
                                id: deleteAfterBox
                                indent: 20
                                enabled: installAfterBox.checked
                                label: qsTr("And delete the console copy once installed")
                            }
                            SwitchRow {
                                id: keepConvertedBox
                                label: qsTr("Keep the packages the converter makes once they are on the console")
                                description: qsTr("Off, a package made from a PS1/PS2 disc or an app folder is deleted from "
                                                  + "the output folder once the console has it — installed, or sent when it "
                                                  + "is not installed. Packages of your own are never touched.")
                            }
                            SwitchRow {
                                id: autoSaveBackupBox
                                label: qsTr("Back up the saves by themselves when the console appears")
                                description: qsTr("The Save vault copies to this PC what is new or changed on the console in "
                                                  + "use once its FTP answers, at most every six hours, and not during Remote "
                                                  + "Play or the install queue. Each save keeps its last backups; nothing is "
                                                  + "ever sent to a console by itself.")
                            }
                        }

                        GroupTitle { text: qsTr("Local HTTP server") }
                        SettingsGroup {
                            SettingRow {
                                label: qsTr("Port")
                                controlWidth: 140
                                MonoField { id: httpPortField; Layout.fillWidth: true }
                            }
                            SwitchRow {
                                id: restrictBox
                                label: qsTr("Only accept requests from the console's IP")
                            }
                        }

                        // The phone page: applied at once, not by Save, like
                        // the code it shows. Off until turned on.
                        GroupTitle { text: qsTr("Phone page") }
                        SettingsGroup {
                            id: phoneGroup
                            readonly property bool ready: typeof webRemote !== "undefined" && webRemote !== null
                            SettingRow {
                                label: qsTr("Open the queue on a phone on this network")
                                description: qsTr("A web page on its own port, only for devices on the local network. "
                                                  + "The phone enters the pairing code once; it can then see the queue, "
                                                  + "cancel or pause, and send files to this PC to install or upload over "
                                                  + "FTP. It cannot change settings, send payloads or delete anything on "
                                                  + "the console.")
                                controlWidth: 0
                                StyledCheck {
                                    Layout.alignment: Qt.AlignRight | Qt.AlignVCenter
                                    checked: phoneGroup.ready && webRemote.enabled
                                    enabled: phoneGroup.ready
                                    Accessible.name: qsTr("Phone page")
                                    onToggled: webRemote.setEnabled(checked)
                                }
                            }
                            SettingRow {
                                visible: phoneGroup.ready && webRemote.error.length > 0
                                label: phoneGroup.ready ? webRemote.error : ""
                                labelColor: Theme.error
                                controlWidth: 0
                            }
                            SettingRow {
                                visible: phoneGroup.ready && webRemote.running
                                label: qsTr("Address")
                                description: qsTr("Open it in the phone's browser.")
                                controlWidth: 0
                                Text {
                                    textFormat: Text.PlainText
                                    text: phoneGroup.ready ? webRemote.url : ""
                                    color: Theme.text
                                    font.family: Theme.fontMono
                                    font.pixelSize: Theme.fontBody
                                }
                                StyledButton {
                                    text: qsTr("Copy")
                                    onClicked: app.copyToClipboard(webRemote.url)
                                }
                            }
                            SettingRow {
                                visible: phoneGroup.ready && webRemote.running
                                label: qsTr("Pairing code")
                                description: qsTr("A new one each time the page starts. A new code does not sign out "
                                                  + "phones already paired.")
                                controlWidth: 0
                                Text {
                                    textFormat: Text.PlainText
                                    text: phoneGroup.ready ? webRemote.pairingCode : ""
                                    color: Theme.text
                                    font.family: Theme.fontMono
                                    font.pixelSize: Theme.fontBody + 6
                                    font.letterSpacing: 4
                                }
                                StyledButton {
                                    text: qsTr("New code")
                                    onClicked: webRemote.rotateCode()
                                }
                            }
                            SettingRow {
                                visible: phoneGroup.ready && webRemote.running
                                label: qsTr("%n device(s) paired", "", phoneGroup.ready ? webRemote.deviceCount : 0)
                                controlWidth: 0
                                StyledButton {
                                    text: qsTr("Disconnect devices")
                                    danger: true
                                    enabled: phoneGroup.ready && webRemote.deviceCount > 0
                                    onClicked: webRemote.disconnectDevices()
                                }
                            }
                            SettingRow {
                                label: qsTr("See and install")
                                description: qsTr("What paired phones may do. When off, they see only whether the console is on.")
                                controlWidth: 0
                                StyledCheck {
                                    Layout.alignment: Qt.AlignRight | Qt.AlignVCenter
                                    checked: phoneGroup.ready && webRemote.libraryAllowed
                                    enabled: phoneGroup.ready
                                    Accessible.name: qsTr("See and install")
                                    onToggled: webRemote.libraryAllowed = checked
                                }
                            }
                            SettingRow {
                                label: qsTr("Folders the phone sees")
                                description: phoneGroup.ready && webRemote.sharedFolders.length > 0
                                    ? qsTr("The packages and the PS1 and PS2 discs in them, ready to install from the phone.")
                                    : qsTr("Choose the folders where your games are: the phone shows them as a library.")
                                controlWidth: 0
                                StyledButton {
                                    text: qsTr("Add folder…")
                                    enabled: phoneGroup.ready
                                    onClicked: sharedFolderDialog.open()
                                }
                            }
                            Repeater {
                                model: phoneGroup.ready ? webRemote.sharedFolders : []
                                SettingRow {
                                    required property string modelData
                                    label: modelData
                                    controlWidth: 0
                                    StyledButton {
                                        text: qsTr("Remove")
                                        onClicked: webRemote.removeSharedFolder(modelData)
                                    }
                                }
                            }
                            SettingRow {
                                label: qsTr("Files from the phone go to")
                                description: phoneGroup.ready ? webRemote.incomingDirectory : ""
                                controlWidth: 0
                                StyledButton {
                                    text: qsTr("Open")
                                    enabled: phoneGroup.ready
                                    onClicked: webRemote.openIncomingFolder()
                                }
                                StyledButton {
                                    text: qsTr("Choose…")
                                    enabled: phoneGroup.ready
                                    onClicked: phoneFolderDialog.open()
                                }
                            }
                            SettingRow {
                                label: qsTr("Largest file a phone may send (GB)")
                                controlWidth: 140
                                MonoField {
                                    Layout.fillWidth: true
                                    enabled: phoneGroup.ready
                                    text: phoneGroup.ready ? String(webRemote.maxUploadGiB) : ""
                                    inputMethodHints: Qt.ImhDigitsOnly
                                    validator: RegularExpressionValidator { regularExpression: /[0-9]{1,4}/ }
                                    onEditingFinished: if (parseInt(text) > 0) webRemote.setMaxUploadGiB(parseInt(text))
                                }
                            }
                        }

                        FolderDialog {
                            id: sharedFolderDialog
                            title: qsTr("Folder the phone sees")
                            onAccepted: webRemote.addSharedFolder(selectedFolder.toString())
                        }
                        FolderDialog {
                            id: phoneFolderDialog
                            title: qsTr("Folder for files from the phone")
                            onAccepted: webRemote.setIncomingDirectory(selectedFolder.toString())
                        }
                    }

                    SettingsPage {
                        eyebrow: qsTr("Streaming")
                        title: qsTr("Remote Play")
                        subtitle: qsTr("The picture, the controller and the window while a console streams.")

                        GroupTitle { text: qsTr("Picture") }
                        SettingsGroup {
                            SettingRow {
                                label: qsTr("Quality")
                                description: qsTr("These three only take effect from the next connection: the video "
                                                  + "profile is agreed with the console when the session starts. "
                                                  + "During the stream, the bar at the bottom shows what is actually "
                                                  + "arriving.")
                                controlWidth: 360
                                StyledCombo {
                                    id: resolutionBox
                                    Layout.fillWidth: true
                                    // 1080p only exists on PS4 Pro and PS5. On a regular
                                    // PS4 the request is lowered to 720p by the console
                                    // itself, and the label says so instead of leaving
                                    // the person thinking the setting does nothing.
                                    model: [qsTr("1080p — PS4 Pro and PS5 only"), qsTr("720p — balanced"),
                                            qsTr("540p"), qsTr("360p — weak network")]
                                }
                                StyledCombo {
                                    id: fpsBox
                                    Layout.preferredWidth: 116
                                    model: ["60 fps", "30 fps"]
                                }
                            }
                            SettingRow {
                                label: qsTr("Bitrate")
                                controlWidth: 200
                                MonoField {
                                    id: bitrateField
                                    Layout.fillWidth: true
                                    placeholderText: qsTr("automatic (kbps)")
                                    inputMethodHints: Qt.ImhDigitsOnly
                                    validator: RegularExpressionValidator { regularExpression: /[0-9]{0,6}/ }
                                }
                            }
                            SwitchRow {
                                id: hardwareBox
                                label: qsTr("Decode video on the graphics card (falls back to the processor if it "
                                            + "cannot)")
                            }
                        }

                        GroupTitle { text: qsTr("Session") }
                        SettingsGroup {
                            SwitchRow {
                                id: fullscreenBox
                                label: qsTr("Full screen on connect")
                            }
                            SwitchRow {
                                id: rumbleBox
                                label: qsTr("Controller rumble")
                            }
                            SwitchRow {
                                id: triggersBox
                                label: qsTr("DualSense adaptive triggers")
                                description: qsTr("On a PS5, the triggers resist as the game asks.")
                            }
                            SwitchRow {
                                id: hapticsBox
                                label: qsTr("PS5 haptics as rumble")
                                description: qsTr("Games that use the DualSense's haptics are felt through "
                                                  + "the controller's rumble.")
                            }
                            SwitchRow {
                                id: touchpadBox
                                label: qsTr("Mouse acts as the touchpad while streaming")
                            }
                        }

                        // The name a TV shows when this PC sends it a registration.
                        GroupTitle {
                            visible: dialog.canTransfer
                            text: qsTr("Sending to a TV")
                        }
                        SettingsGroup {
                            visible: dialog.canTransfer
                            SettingRow {
                                label: qsTr("This PC's name")
                                description: pcNameField.ok
                                    ? qsTr("Shown on the TV when you send it a registration. No digits.")
                                    : qsTr("Not saved: use 1 to 96 bytes with a letter, and no digits or control characters.")
                                controlWidth: 260
                                StyledField {
                                    id: pcNameField
                                    readonly property bool ok: !dialog.canTransfer || transfer.pcNameOk(text.trim())
                                    Layout.fillWidth: true
                                    placeholderText: "OrbisLink PC"
                                    maximumLength: 96
                                }
                            }
                        }

                        // Screenshots (F12) and recordings (F10) of the picture, on this PC.
                        GroupTitle { text: qsTr("Screenshots and recordings") }
                        SettingsGroup {
                            SettingRow {
                                label: qsTr("Folder")
                                description: qsTr("Screenshots are PNG at the stream's full size. Recordings keep the "
                                                  + "stream exactly as it arrives (MKV, no re-encoding), so their "
                                                  + "quality is the resolution and bitrate above. Empty: Pictures/OrbisLink.")
                                controlWidth: 360
                                MonoField {
                                    id: capturesFolderField
                                    Layout.fillWidth: true
                                    placeholderText: qsTr("Pictures/OrbisLink")
                                }
                                StyledButton {
                                    text: qsTr("Choose…")
                                    onClicked: capturesFolderDialog.open()
                                }
                            }
                        }

                        // The Account ID is chosen per console, from the saved ones.
                        RowLayout {
                            Layout.fillWidth: true
                            Layout.topMargin: 4
                            Layout.leftMargin: 4
                            spacing: 10
                            Icon {
                                Layout.alignment: Qt.AlignTop
                                name: "id-card"
                                size: 16
                                color: Theme.brass
                            }
                            Text {
                                textFormat: Text.PlainText
                                Layout.fillWidth: true
                                text: qsTr("The Account ID each console registers with is chosen in Consoles (Edit), "
                                           + "from the ones saved in Account IDs.")
                                color: Theme.textSecondary
                                font.pixelSize: Theme.fontSmall
                                wrapMode: Text.WordWrap
                            }
                        }
                    }

                    SettingsPage {
                        id: lookPage
                        eyebrow: qsTr("Appearance")
                        title: qsTr("Personalisation")
                        subtitle: qsTr("The theme, what is behind the glass, and the colours on top. Everything "
                                       + "changes at once; a look can be saved to come back to.")

                        // The colours one can change; everything else is made from them.
                        readonly property var colourKeys: [
                            { key: "accent", label: qsTr("Accent"),
                              hint: qsTr("Buttons, selection, links and the console in use") },
                            { key: "hen", label: qsTr("Jailbreak"),
                              hint: qsTr("GoldHEN, etaHEN, HEN: the console chip, badges and cards") },
                            { key: "ok", label: qsTr("Available"),
                              hint: qsTr("Services that answer, finished tasks") },
                            { key: "warn", label: qsTr("Checking"),
                              hint: qsTr("Services being checked, warnings") },
                            { key: "error", label: qsTr("Error"),
                              hint: qsTr("Errors, services that do not answer") },
                            { key: "background", label: qsTr("Window background"), hint: "" },
                            { key: "panel", label: qsTr("Panels"),
                              hint: qsTr("The navigation, the side panels, dialogs and plates") },
                            { key: "text", label: qsTr("Text"), hint: "" }
                        ]

                        // While dragging in the picker the colour changes on screen at
                        // once; it is written to the settings a moment after it stops.
                        property string pendingKey: ""
                        property string pendingColour: ""
                        Timer {
                            id: commitColour
                            interval: 80
                            onTriggered: app.setThemeColor(lookPage.pendingKey, lookPage.pendingColour)
                        }

                        ColorPicker {
                            id: colourPicker
                            property string key: ""
                            onPicked: (value) => {
                                lookPage.pendingKey = key
                                lookPage.pendingColour = value.toString()
                                commitColour.restart()
                            }
                        }

                        // ── The appearance: the same choice as at the foot of the
                        // navigation, with a small picture of each.
                        GroupTitle { text: qsTr("Theme") }
                        SettingsGroup {
                            GridLayout {
                                Layout.fillWidth: true
                                Layout.topMargin: 16
                                Layout.bottomMargin: 16
                                columns: width > 560 ? 3 : 2
                                columnSpacing: 12
                                rowSpacing: 12
                                Repeater {
                                    // Each appearance's own colours (artwork: these do
                                    // not follow the theme in use, they show the others).
                                    model: [
                                        { name: "dark", label: qsTr("Dark"), icon: "moon",
                                          bg: "#141416", pane: "#28282C", ink: "#F4F1EA", tint: "#9EBCD8" },
                                        { name: "glass", label: qsTr("Glass"), icon: "contrast",
                                          bg: "#17161A", pane: "#38373D", ink: "#FBF9F5", tint: "#A9C6E0" },
                                        { name: "light", label: qsTr("Light"), icon: "sun",
                                          bg: "#E7E2DA", pane: "#FFFFFF", ink: "#1C1B19", tint: "#4A7AA3" },
                                        { name: "orbit-graphite", label: qsTr("Orbit · Graphite"), icon: "globe",
                                          bg: "#0B0B0D", pane: "#232328", ink: "#F4F1EA", tint: "#D2E1F0" },
                                        { name: "orbit-indigo", label: qsTr("Orbit · Indigo"), icon: "globe",
                                          bg: "#06050D", pane: "#2A2152", ink: "#EEF6FF", tint: "#AFBEFF" },
                                        { name: "custom", label: qsTr("Custom"), icon: "sparkles",
                                          bg: "", pane: "", ink: "", tint: "" }
                                    ]
                                    delegate: Rectangle {
                                        id: themeCard
                                        required property var modelData
                                        readonly property bool custom: modelData.name === "custom"
                                        readonly property bool chosen: custom ? app.customLook
                                                                       : Theme.name === modelData.name && !app.customLook
                                        Layout.fillWidth: true
                                        Layout.preferredHeight: 112
                                        radius: 16
                                        color: chosen ? (Theme.light ? Qt.rgba(1, 1, 1, 0.95) : Qt.rgba(1, 1, 1, 0.12))
                                             : themeArea.containsMouse ? Theme.controlHover : Theme.controlFill
                                        border.width: chosen ? 2 : 1
                                        border.color: chosen ? Theme.accent
                                                    : Theme.light ? Theme.lightHairline : Theme.glassEdge
                                        Behavior on color { ColorAnimation { duration: Theme.fast } }
                                        Accessible.role: Accessible.RadioButton
                                        Accessible.name: modelData.label
                                        Accessible.checked: chosen

                                        // A small window of that appearance: its room,
                                        // a pane, a line of text and its accent.
                                        Rectangle {
                                            id: thumb
                                            anchors.left: parent.left
                                            anchors.right: parent.right
                                            anchors.top: parent.top
                                            anchors.margins: 8
                                            height: 64
                                            radius: 10
                                            clip: true
                                            color: themeCard.custom ? Theme.background : themeCard.modelData.bg
                                            border.width: 1
                                            border.color: Theme.light ? Theme.lightHairline : Theme.glassEdge
                                            Rectangle {
                                                x: 8; y: 8
                                                width: parent.width * 0.30
                                                height: parent.height - 16
                                                radius: 6
                                                color: themeCard.custom ? Theme.panel : themeCard.modelData.pane
                                                opacity: 0.9
                                            }
                                            Rectangle {
                                                x: parent.width * 0.30 + 16; y: 12
                                                width: parent.width * 0.42
                                                height: 6
                                                radius: 3
                                                color: themeCard.custom ? Theme.ink : themeCard.modelData.ink
                                                opacity: 0.85
                                            }
                                            Rectangle {
                                                x: parent.width * 0.30 + 16; y: 24
                                                width: parent.width * 0.28
                                                height: 4
                                                radius: 2
                                                color: themeCard.custom ? Theme.ink : themeCard.modelData.ink
                                                opacity: 0.4
                                            }
                                            Rectangle {
                                                x: parent.width * 0.30 + 16
                                                y: parent.height - 22
                                                width: 34
                                                height: 12
                                                radius: 6
                                                color: themeCard.custom ? Theme.accent : themeCard.modelData.tint
                                            }
                                        }
                                        Row {
                                            anchors.left: parent.left
                                            anchors.leftMargin: 12
                                            anchors.bottom: parent.bottom
                                            anchors.bottomMargin: 10
                                            spacing: 7
                                            Icon {
                                                anchors.verticalCenter: parent.verticalCenter
                                                name: themeCard.modelData.icon
                                                size: 14
                                                color: themeCard.chosen ? Theme.accent : Theme.textSecondary
                                            }
                                            Text {
                                                textFormat: Text.PlainText
                                                anchors.verticalCenter: parent.verticalCenter
                                                text: themeCard.modelData.label
                                                color: Theme.text
                                                font.pixelSize: Theme.fontSmall
                                                font.weight: themeCard.chosen ? Font.DemiBold : Font.Normal
                                            }
                                        }
                                        MouseArea {
                                            id: themeArea
                                            anchors.fill: parent
                                            hoverEnabled: true
                                            cursorShape: Qt.PointingHandCursor
                                            // A plain appearance sets the custom colours
                                            // aside; the custom look brings them back (the
                                            // colours below are where one is made).
                                            onClicked: {
                                                if (themeCard.custom)
                                                    app.applyCustomLook()
                                                else
                                                    app.setTheme(themeCard.modelData.name)
                                            }
                                        }
                                    }
                                }
                            }
                        }

                        // ── Behind the glass: the room, or a picture of one's own.
                        GroupTitle { text: qsTr("Background") }
                        SettingsGroup {
                            // Orbit: its scene is the background; its palette
                            // and how it moves (both reachable by keyboard).
                            SettingRow {
                                visible: Theme.orbit
                                label: qsTr("Orbit palette")
                                StyledCombo {
                                    Layout.fillWidth: true
                                    Accessible.name: qsTr("Orbit palette")
                                    model: [qsTr("Graphite"), qsTr("Indigo")]
                                    currentIndex: Theme.name === "orbit-indigo" ? 1 : 0
                                    onActivated: (index) => app.setTheme(index === 1 ? "orbit-indigo" : "orbit-graphite")
                                }
                            }
                            SettingRow {
                                visible: Theme.orbit
                                label: qsTr("Background animation")
                                description: qsTr("Reduced draws 15 frames a second instead of 30. It stands still "
                                                  + "while Remote Play streams and while the window is minimised or "
                                                  + "hidden.")
                                StyledCombo {
                                    readonly property var modes: ["on", "reduced", "off"]
                                    Layout.fillWidth: true
                                    Accessible.name: qsTr("Background animation")
                                    model: [qsTr("On"), qsTr("Reduced (15 fps)"), qsTr("Off")]
                                    currentIndex: Math.max(0, modes.indexOf(app.backgroundAnimation))
                                    onActivated: (index) => app.setBackgroundAnimation(modes[index])
                                }
                            }
                            SettingRow {
                                readonly property bool custom: app.backgroundUrl.length > 0
                                visible: !Theme.orbit
                                label: qsTr("Picture")
                                description: custom
                                             ? qsTr("Yours, out of focus behind the glass.")
                                             : qsTr("The room the app comes with. Choose a picture of your own to "
                                                    + "put behind the glass.")
                                controlWidth: 0

                                // What is behind the glass now, in small.
                                Rectangle {
                                    Layout.preferredWidth: 92
                                    Layout.preferredHeight: 56
                                    radius: 12
                                    color: Theme.controlFill
                                    border.width: 1
                                    border.color: Theme.glassEdge
                                    Image {
                                        anchors.fill: parent
                                        anchors.margins: 3
                                        source: app.backgroundUrl.length > 0 ? app.backgroundUrl
                                              : Theme.light ? "qrc:/icons/room-light.jpg" : "qrc:/icons/room-dark.jpg"
                                        sourceSize.width: 184
                                        fillMode: Image.PreserveAspectCrop
                                        asynchronous: true
                                        smooth: true
                                    }
                                }
                                StyledButton {
                                    text: qsTr("Choose…")
                                    iconName: "image"
                                    onClicked: backgroundDialog.open()
                                }
                                StyledToolButton {
                                    visible: app.backgroundUrl.length > 0
                                    iconName: "rotate-ccw"
                                    iconSize: 15
                                    Accessible.name: qsTr("Back to the room")
                                    ToolTip.visible: hovered
                                    ToolTip.text: qsTr("Back to the room")
                                    onClicked: app.clearBackground()
                                }
                            }
                            SwitchRow {
                                visible: app.backgroundUrl.length > 0 && !Theme.orbit
                                label: qsTr("Colours from the picture")
                                description: qsTr("On: the background, the panes, the accent and the champagne take "
                                                  + "the picture's colours, in the light or dark of the theme in use. "
                                                  + "Off: the picture stays, with the theme's own colours.")
                                checked: app.backgroundPalette
                                onCheckedChanged: app.setBackgroundPalette(checked)
                            }
                            SettingRow {
                                id: blurRow
                                visible: app.backgroundUrl.length > 0 && !Theme.orbit
                                label: qsTr("Blur")
                                description: qsTr("How out of focus the picture is. The glass reads best over a "
                                                  + "picture that is well blurred.")
                                controlWidth: 220
                                Slider {
                                    id: blurSlider
                                    Layout.fillWidth: true
                                    from: 0
                                    to: 100
                                    stepSize: 5
                                    value: app.backgroundBlur
                                    onPressedChanged: if (!pressed) app.setBackgroundBlur(value)
                                    Accessible.name: blurRow.label
                                    background: Rectangle {
                                        x: blurSlider.leftPadding
                                        y: blurSlider.topPadding + blurSlider.availableHeight / 2 - height / 2
                                        width: blurSlider.availableWidth
                                        height: 4
                                        radius: 2
                                        color: Theme.light ? Qt.rgba(0, 0, 0, 0.10) : Qt.rgba(1, 1, 1, 0.14)
                                        Rectangle {
                                            width: blurSlider.visualPosition * parent.width
                                            height: parent.height
                                            radius: 2
                                            color: Theme.accent
                                        }
                                    }
                                    handle: Rectangle {
                                        x: blurSlider.leftPadding + blurSlider.visualPosition
                                           * (blurSlider.availableWidth - width)
                                        y: blurSlider.topPadding + blurSlider.availableHeight / 2 - height / 2
                                        width: 20
                                        height: 20
                                        radius: 10
                                        color: "#FBFAF7"
                                        border.width: 1
                                        border.color: Theme.light ? Qt.rgba(0, 0, 0, 0.12) : Qt.rgba(1, 1, 1, 0.6)
                                        scale: blurSlider.pressed ? 1.08 : 1
                                        Behavior on scale { NumberAnimation { duration: Theme.fast } }
                                    }
                                }
                                Text {
                                    textFormat: Text.PlainText
                                    Layout.preferredWidth: 34
                                    horizontalAlignment: Text.AlignRight
                                    text: Math.round(blurSlider.value) + "%"
                                    color: Theme.textSecondary
                                    font.family: Theme.fontMono
                                    font.pixelSize: Theme.fontSmall
                                }
                            }
                            SwitchRow {
                                visible: !Theme.orbit
                                label: qsTr("Water light")
                                description: qsTr("Light moves slowly over the background, as through water — only "
                                                  + "behind the glass. It rests while Remote Play streams and while "
                                                  + "the window is in the background.")
                                checked: app.backgroundMotion
                                onCheckedChanged: app.setBackgroundMotion(checked)
                            }
                        }

                        FileDialog {
                            id: backgroundDialog
                            title: qsTr("Picture for the background")
                            fileMode: FileDialog.OpenFile
                            nameFilters: [qsTr("Pictures (*.jpg *.jpeg *.png *.webp *.bmp)"), qsTr("All files (*)")]
                            onAccepted: app.chooseBackground(selectedFile.toString())
                        }

                        RowLayout {
                            Layout.fillWidth: true
                            Layout.topMargin: 12
                            spacing: 10
                            Eyebrow {
                                Layout.fillWidth: true
                                Layout.leftMargin: 4
                                text: qsTr("Colours")
                            }
                            StyledButton {
                                text: qsTr("Theme's colours")
                                chip: true
                                iconName: "rotate-ccw"
                                enabled: Object.keys(app.themeColors).length > 0
                                ToolTip.visible: hovered
                                ToolTip.text: qsTr("Every colour back to the theme's own")
                                onClicked: app.resetThemeColors()
                            }
                        }
                        SettingsGroup {
                            Repeater {
                                model: lookPage.colourKeys
                                SettingRow {
                                    id: colourRow
                                    required property var modelData
                                    readonly property bool changed: app.themeColors[modelData.key] !== undefined
                                    label: modelData.label
                                    description: modelData.hint
                                    controlWidth: 0

                                    StyledToolButton {
                                        opacity: colourRow.changed ? 1 : 0
                                        enabled: colourRow.changed
                                        iconName: "rotate-ccw"
                                        iconSize: 15
                                        Accessible.name: qsTr("Back to the theme's colour")
                                        ToolTip.visible: hovered
                                        ToolTip.text: qsTr("Back to the theme's colour")
                                        onClicked: app.setThemeColor(colourRow.modelData.key, "")
                                    }
                                    // The swatch: the colour in use and its code; a click opens the picker.
                                    Rectangle {
                                        id: swatch
                                        Layout.preferredWidth: 124
                                        Layout.preferredHeight: 36
                                        radius: height / 2
                                        color: Theme.controlFill
                                        border.width: 1
                                        border.color: swatchArea.containsMouse ? Theme.alpha(Theme.accent, 0.6)
                                                                               : Theme.glassEdge
                                        readonly property color shown: Theme[colourRow.modelData.key]
                                        Accessible.role: Accessible.Button
                                        Accessible.name: colourRow.modelData.label
                                        Row {
                                            anchors.verticalCenter: parent.verticalCenter
                                            x: 6
                                            spacing: 9
                                            Rectangle {
                                                width: 24
                                                height: 24
                                                radius: 12
                                                color: swatch.shown
                                                border.width: 1
                                                border.color: Theme.alpha(Theme.ink, 0.25)
                                            }
                                            Text {
                                                textFormat: Text.PlainText
                                                anchors.verticalCenter: parent.verticalCenter
                                                text: Qt.rgba(swatch.shown.r, swatch.shown.g, swatch.shown.b, 1)
                                                      .toString().toUpperCase()
                                                color: Theme.text
                                                font.family: Theme.fontMono
                                                font.pixelSize: Theme.fontSmall
                                            }
                                        }
                                        MouseArea {
                                            id: swatchArea
                                            anchors.fill: parent
                                            hoverEnabled: true
                                            cursorShape: Qt.PointingHandCursor
                                            onClicked: {
                                                colourPicker.key = colourRow.modelData.key
                                                colourPicker.load(Qt.rgba(swatch.shown.r, swatch.shown.g,
                                                                          swatch.shown.b, 1))
                                                colourPicker.parent = swatch
                                                colourPicker.x = swatch.width - colourPicker.width
                                                // Below the colour, or above it when the window
                                                // has no room left below.
                                                var below = swatch.mapToItem(null, 0, swatch.height).y
                                                var room = (swatch.Window.height || 0) - below
                                                colourPicker.y = room > colourPicker.implicitHeight + 16
                                                               ? swatch.height + 6
                                                               : -colourPicker.implicitHeight - 6
                                                colourPicker.open()
                                            }
                                        }
                                    }
                                }
                            }
                        }

                        GroupTitle { text: qsTr("Saved looks") }
                        SettingsGroup {
                            Text {
                                textFormat: Text.PlainText
                                visible: app.themePresets.length === 0
                                Layout.fillWidth: true
                                Layout.topMargin: 14
                                Layout.bottomMargin: 6
                                wrapMode: Text.WordWrap
                                color: Theme.textSecondary
                                font.pixelSize: Theme.fontSmall
                                text: qsTr("None yet. Give the look in use a name below to keep it.")
                            }

                            Repeater {
                                model: app.themePresets
                                Item {
                                    id: presetRow
                                    required property var modelData
                                    Layout.fillWidth: true
                                    implicitHeight: 62
                                    Rectangle {
                                        visible: presetRow.y > 1
                                        width: parent.width
                                        height: 1
                                        color: Theme.glassEdge
                                    }
                                    RowLayout {
                                        anchors.fill: parent
                                        spacing: 14
                                        // Its colours at a glance (the theme's own where it kept none).
                                        Row {
                                            spacing: -6
                                            Repeater {
                                                model: ["accent", "hen", "background", "panel"]
                                                Rectangle {
                                                    required property string modelData
                                                    width: 24
                                                    height: 24
                                                    radius: 12
                                                    color: presetRow.modelData.colors[modelData] || Theme.controlFill
                                                    border.width: 2
                                                    border.color: Theme.panelFill
                                                }
                                            }
                                        }
                                        ColumnLayout {
                                            Layout.fillWidth: true
                                            spacing: 1
                                            Text {
                                                textFormat: Text.PlainText
                                                Layout.fillWidth: true
                                                text: presetRow.modelData.name
                                                color: Theme.text
                                                font.pixelSize: Theme.fontBody
                                                font.weight: Font.Medium
                                                elide: Text.ElideRight
                                            }
                                            Text {
                                                textFormat: Text.PlainText
                                                text: presetRow.modelData.theme === "light" ? qsTr("Light theme")
                                                    : presetRow.modelData.theme === "glass" ? qsTr("Glass theme")
                                                    : qsTr("Dark theme")
                                                color: Theme.textSecondary
                                                font.pixelSize: Theme.fontSmall
                                            }
                                        }
                                        StyledButton {
                                            readonly property bool inUse: app.customLook
                                                                          && app.activePreset === presetRow.modelData.name
                                            text: inUse ? qsTr("In use") : qsTr("Apply")
                                            chip: true
                                            primary: inUse
                                            enabled: !inUse
                                            onClicked: app.applyThemePreset(presetRow.modelData.name)
                                        }
                                        StyledToolButton {
                                            iconName: "trash"
                                            iconSize: 15
                                            danger: true
                                            Accessible.name: qsTr("Delete this look")
                                            ToolTip.visible: hovered
                                            ToolTip.text: qsTr("Delete this look")
                                            onClicked: app.deleteThemePreset(presetRow.modelData.name)
                                        }
                                    }
                                }
                            }

                            Item {
                                Layout.fillWidth: true
                                implicitHeight: saveLookRow.implicitHeight + 28
                                Rectangle { width: parent.width; height: 1; color: Theme.glassEdge }
                                RowLayout {
                                    id: saveLookRow
                                    anchors.left: parent.left
                                    anchors.right: parent.right
                                    anchors.verticalCenter: parent.verticalCenter
                                    spacing: 8
                                    StyledField {
                                        id: presetName
                                        Layout.fillWidth: true
                                        placeholderText: qsTr("Name of the look in use")
                                        onAccepted: saveLook.clicked()
                                    }
                                    StyledButton {
                                        id: saveLook
                                        text: qsTr("Save look")
                                        iconName: "save"
                                        enabled: presetName.text.trim().length > 0
                                        onClicked: {
                                            app.saveThemePreset(presetName.text)
                                            presetName.text = ""
                                        }
                                    }
                                }
                            }
                        }
                    }

                    SettingsPage {
                        eyebrow: qsTr("Application")
                        title: qsTr("General")
                        subtitle: qsTr("The language, how new versions are found, and the options for "
                                       + "those who know what they do.")

                        GroupTitle { text: qsTr("Language") }
                        SettingsGroup {
                            SettingRow {
                                label: qsTr("Language")
                                description: qsTr("Changes the next time the app opens. The theme is picked at "
                                                  + "the foot of the navigation.")
                                controlWidth: 220
                                StyledCombo {
                                    id: languageBox
                                    Layout.fillWidth: true
                                    model: ["English", "Português"]
                                }
                            }
                        }

                        GroupTitle { text: qsTr("Updates") }
                        SettingsGroup {
                            SwitchRow {
                                id: updatesBox
                                label: qsTr("Updates over the internet")
                                description: checked
                                      ? qsTr("On start, looks for a new version in the repository below and asks "
                                             + "before installing. Nothing is installed without your click.")
                                      : qsTr("Off: the app does not go online looking for versions. \"Check now\" "
                                             + "still works.")
                            }
                            SettingRow {
                                label: qsTr("Repository")
                                description: qsTr("Releases are read from the GitHub API and the repository has to be "
                                                  + "public. \"Check now\" saves the settings first.")
                                MonoField {
                                    id: updateRepoField
                                    Layout.fillWidth: true
                                    placeholderText: "owner/name"
                                }
                            }
                            SettingRow {
                                label: qsTr("Channel")
                                StyledCombo {
                                    id: updateChannelBox
                                    Layout.fillWidth: true
                                    model: [qsTr("Stable"), qsTr("Testing (branch builds)")]
                                }
                            }
                            // On the test builds: the stable channel, apart. A newer stable
                            // version is lit in pink; a click offers to switch.
                            Item {
                                id: stableBox
                                readonly property bool fresh: app.stableUpdateVersion.length > 0
                                visible: updateChannelBox.currentIndex === 1
                                Layout.fillWidth: true
                                implicitHeight: stableCard.height + 28
                                Rectangle {
                                    width: parent.width
                                    height: 1
                                    color: Theme.glassEdge
                                }
                                Rectangle {
                                    id: stableCard
                                    anchors.left: parent.left
                                    anchors.right: parent.right
                                    anchors.verticalCenter: parent.verticalCenter
                                    height: stableColumn.implicitHeight + 16
                                    radius: Theme.radiusField
                                    // Always night, so the pink reads in every theme.
                                    color: "#141019"
                                    border.width: 1
                                    border.color: stableBox.fresh
                                                  ? (stableArea.containsMouse ? "#FF4FD8" : Qt.rgba(1, 0.31, 0.85, 0.55))
                                                  : Qt.rgba(1, 1, 1, 0.10)
                                    Behavior on border.color { ColorAnimation { duration: Theme.fast } }
                                    ColumnLayout {
                                        id: stableColumn
                                        anchors.left: parent.left
                                        anchors.right: parent.right
                                        anchors.top: parent.top
                                        anchors.topMargin: 4
                                        spacing: 0
                                        // Plain text: the glowing Canvas lettering it once had
                                        // took seconds to draw on the processor, and the whole
                                        // settings window waited for it each time it opened.
                                        Text {
                                            textFormat: Text.PlainText
                                            Layout.alignment: Qt.AlignHCenter
                                            Layout.topMargin: 6
                                            Layout.bottomMargin: 4
                                            text: stableBox.fresh ? qsTr("STABLE %1").arg(app.stableUpdateVersion)
                                                                  : qsTr("STABLE")
                                            color: stableBox.fresh ? "#FF8FE5" : "#F6F3EE"
                                            font.family: Theme.fontMono
                                            font.pixelSize: 22
                                            font.weight: Font.DemiBold
                                            font.letterSpacing: 2.2
                                        }
                                        Text {
                                            textFormat: Text.PlainText
                                            Layout.fillWidth: true
                                            Layout.leftMargin: 16
                                            Layout.rightMargin: 16
                                            horizontalAlignment: Text.AlignHCenter
                                            wrapMode: Text.WordWrap
                                            color: stableBox.fresh ? "#F6C6EC" : Qt.rgba(246 / 255, 243 / 255, 238 / 255, 0.6)
                                            font.pixelSize: Theme.fontSmall
                                            text: stableBox.fresh
                                                  ? qsTr("A new stable version is out. Click to leave the test builds "
                                                         + "and update to it.")
                                                  : qsTr("No stable version newer than this test build. \"Check now\" "
                                                         + "looks again.")
                                        }
                                    }
                                    MouseArea {
                                        id: stableArea
                                        anchors.fill: parent
                                        enabled: stableBox.fresh
                                        hoverEnabled: true
                                        cursorShape: stableBox.fresh ? Qt.PointingHandCursor : Qt.ArrowCursor
                                        onClicked: stableConfirm.open()
                                    }
                                }
                            }
                            SettingRow {
                                label: app.updateMessage.length > 0 ? app.updateMessage : qsTr("Look for a new version now")
                                labelColor: app.updateState === "error"
                                            ? (Theme.light ? Qt.darker(Theme.error, 1.3) : Theme.error)
                                          : app.updateState === "available"
                                            ? (Theme.light ? Qt.darker(Theme.ok, 1.3) : Theme.ok)
                                          : Theme.text
                                controlWidth: 0
                                StyledButton {
                                    text: qsTr("Check now")
                                    iconName: "refresh"
                                    enabled: app.updateState !== "checking"
                                             && app.updateState !== "downloading"
                                    onClicked: dialog.checkUpdatesNow()
                                }
                            }
                        }

                        GroupTitle { text: qsTr("Tips") }
                        SettingsGroup {
                            // Applies at once, like the card's own "×".
                            SwitchRow {
                                id: siblingTipBox
                                objectName: "siblingTipSwitch"
                                label: qsTr("Show tips about OrbisLink TV")
                                description: qsTr("A card under the consoles about the same author's app for "
                                                  + "Android TV. It makes no network requests.")
                                checked: app.showSiblingTip
                                onCheckedChanged: app.setShowSiblingTip(checked)
                            }
                        }

                        GroupTitle { text: qsTr("Advanced") }
                        SettingsGroup {
                            SwitchRow {
                                id: advancedBox
                                labelColor: Theme.light ? Qt.darker(Theme.warn, 1.3) : Theme.warn
                                label: qsTr("Advanced mode: allows writing to the FTP system areas")
                            }
                            SwitchRow {
                                id: debugBox
                                label: qsTr("Verbose log (debug)")
                            }
                        }
                    }

                    // What was left on the console's drives: nothing there goes by itself.
                    SettingsPage {
                        id: storagePage
                        objectName: "storagePage"
                        eyebrow: qsTr("Console in use")
                        title: qsTr("Storage")
                        subtitle: qsTr("What OrbisLink left on the console: transfers that stopped and earlier copies of "
                                       + "apps, from this PC or from another device. Nothing here is deleted by itself.")
                        readonly property bool wanted: dialog.opened && dialog.section === 6
                        readonly property bool toLook: wanted && !leftovers.scanned && !leftovers.busy
                                                       && !leftovers.messageIsError
                        onToLookChanged: if (toLook) Qt.callLater(leftovers.refresh)

                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 12
                            Text {
                                textFormat: Text.PlainText
                                Layout.fillWidth: true
                                objectName: "storageTotal"
                                wrapMode: Text.WordWrap
                                color: Theme.text
                                font.pixelSize: Theme.fontBody
                                font.weight: Font.Medium
                                text: leftovers.items.length > 0
                                      ? qsTr("%n item(s), %1 in all", "", leftovers.items.length).arg(leftovers.total)
                                      : leftovers.busy ? qsTr("Looking on the console…")
                                      : leftovers.scanned ? qsTr("Nothing was left on the console.") : ""
                            }
                            StyledButton {
                                objectName: "storageRefresh"
                                text: qsTr("Look again")
                                iconName: "refresh"
                                enabled: !leftovers.busy
                                onClicked: leftovers.refresh()
                            }
                        }
                        Text {
                            Layout.fillWidth: true
                            visible: text.length > 0
                            wrapMode: Text.WordWrap
                            textFormat: Text.PlainText
                            color: leftovers.messageIsError ? (Theme.light ? Qt.darker(Theme.error, 1.3) : Theme.error)
                                                            : Theme.textSecondary
                            font.pixelSize: Theme.fontSmall
                            text: leftovers.message
                            Accessible.role: Accessible.AlertMessage
                            Accessible.name: text
                        }
                        SettingsGroup {
                            visible: leftovers.items.length > 0
                            Repeater {
                                model: leftovers.items
                                SettingRow {
                                    id: leftoverRow
                                    required property var modelData
                                    label: modelData.name
                                    description: modelData.row
                                    controlWidth: 0
                                    StyledButton {
                                        objectName: "storageDelete"
                                        text: qsTr("Delete…")
                                        iconName: "trash"
                                        enabled: !leftovers.busy
                                        Accessible.name: qsTr("Delete %1").arg(leftoverRow.modelData.name)
                                        onClicked: {
                                            leftoverConfirm.payload = leftoverRow.modelData.path
                                            leftoverConfirm.body = leftoverRow.modelData.question
                                            leftoverConfirm.open()
                                        }
                                    }
                                }
                            }
                        }
                    }

                    SettingsPage {
                        AboutPage {
                            onCheckUpdates: dialog.checkUpdatesNow()
                        }
                    }
                }

                // The dialog's round close button, over the top right of every page.
                DialogHeader.GlassDisc {
                    anchors.top: parent.top
                    anchors.right: parent.right
                    anchors.topMargin: 22
                    anchors.rightMargin: 22
                    z: 2
                    iconName: "close"
                    Accessible.name: qsTr("Close")
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Close")
                    onClicked: dialog.close()
                }
            }

            // ── The actions: the wizard on the left, cancel and save on the right.
            EngravedRule { Layout.fillWidth: true; Layout.leftMargin: 28; Layout.rightMargin: 28; star: false }
            RowLayout {
                Layout.fillWidth: true
                Layout.preferredHeight: Theme.dialogFooter
                Layout.leftMargin: 28
                Layout.rightMargin: 28
                spacing: 10
                StyledButton {
                    text: qsTr("Setup wizard…")
                    iconName: "sparkles"
                    minimumWidth: 130
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("See the three first-run steps again")
                    onClicked: dialog.openWizard()
                }
                Item { Layout.fillWidth: true }
                StyledButton {
                    text: qsTr("Cancel")
                    minimumWidth: 110
                    onClicked: dialog.close()
                }
                StyledButton {
                    text: qsTr("Save")
                    minimumWidth: 110
                    primary: true
                    onClicked: dialog.save()
                }
            }
        }
    }

    // Leaving the test builds for a newer stable version: asked first.
    Dialog {
        id: stableConfirm
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(460, parent.width - 32)
        modal: true
        padding: 0
        Overlay.modal: Rectangle { color: Theme.scrim }
        background: ShelfTile.DialogGlass {}
        header: DialogHeader {
            eyebrow: qsTr("Updates")
            title: qsTr("Switch to the stable version %1?").arg(app.stableUpdateVersion)
            dialog: stableConfirm
        }
        contentItem: Text {
            textFormat: Text.PlainText
            leftPadding: Theme.dialogMargin
            rightPadding: Theme.dialogMargin
            topPadding: 6
            bottomPadding: 6
            wrapMode: Text.WordWrap
            color: Theme.textSecondary
            font.pixelSize: 13
            text: qsTr("The channel becomes Stable and version %1 is offered now. Test builds are not "
                       + "offered any more until you choose Testing again.").arg(app.stableUpdateVersion)
        }
        footer: Item {
            implicitHeight: Theme.dialogFooter
            RowLayout {
                anchors.fill: parent
                anchors.margins: Theme.dialogInner
                anchors.leftMargin: Theme.dialogMargin
                anchors.rightMargin: Theme.dialogMargin
                spacing: 8
                Item { Layout.fillWidth: true }
                StyledButton {
                    text: qsTr("Cancel")
                    onClicked: stableConfirm.close()
                }
                StyledButton {
                    text: qsTr("Switch and update")
                    iconName: "download"
                    solid: true
                    onClicked: {
                        stableConfirm.close()
                        // What the dialog shows follows, so Save keeps the stable channel.
                        updateChannelBox.currentIndex = 0
                        app.switchToStableUpdate()
                    }
                }
            }
        }
    }

    ConfirmDialog {
        id: leftoverConfirm
        objectName: "leftoverConfirm"
        heading: qsTr("Delete it from the console?")
        confirmText: qsTr("Delete")
        onConfirmed: (path) => leftovers.remove(path, true)
    }

    FolderDialog {
        id: capturesFolderDialog
        title: qsTr("Where to save screenshots and recordings")
        onAccepted: {
            var path = decodeURIComponent(selectedFolder.toString().replace(/^file:\/\/\/?/, Qt.platform.os === "windows" ? "" : "/"))
            capturesFolderField.text = path
        }
    }
}
