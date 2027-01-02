// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The settings: the dialog shell (title and close at the top, Save and
// Cancel at the foot), the sections on the left (the open one on the
// selection fill with the azure mark, then the update check and About) and
// the open section on the right. A section is a title, a line on what it is
// for, and groups: a group label over a card of rows, each row what it is
// (and what it does) on the left and its control on the right, every
// control of a card on the card's one right edge.
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic
import QtQuick.Layouts
import QtQuick.Dialogs

GlassDialog {
    id: dialog
    // The console in use is a PS5: the FTP port being edited is its own.
    property bool consoleIsPs5: false
    size: "xl"
    title: qsTr("Settings")
    // As tall as the window allows, up to the sheet's own height.
    height: parent ? Math.min(parent.height - 2 * Theme.space6, Theme.settingsSheetHeight) : Theme.settingsSheetHeight
    leftPadding: 0
    rightPadding: 0
    bottomPadding: 0

    // The widths of the controls in a row: a field or a list, and a number.
    readonly property int fieldWidth: Theme.settingsFieldWidth
    readonly property int numberWidth: Theme.settingsNumberWidth

    // The section shown on the right: 0 Consoles, 1 Account IDs, 2 Console in
    // use, 3 Remote Play, 4 Appearance, 5 General, 6 Storage, 7 About.
    property int section: 0

    // While a Remote Play session runs on the console in use, its IP stays
    // as it is: changing it would point FTP and the installer somewhere else
    // while the picture still comes from this console. (A session on another
    // console does not hold this one.)
    readonly property bool sessionActive: window.inSession(app.consoleAddress)

    property var values: ({})
    // Sending a registration to OrbisLinkTV is built in (it needs OpenSSL).
    readonly property bool canTransfer: typeof transfer !== "undefined" && transfer !== null

    // "Prepare the console" lives in Main.qml; from here we only ask for it.
    signal prepareConsole()
    signal aboutToLoad()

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

    // The check's result: its icon and the colour of its words.
    readonly property string probeIcon: probeState === "ok" ? "check-circle"
        : probeState === "partial" ? "warning"
        : probeState === "fail" ? "circle-x"
        : probeState === "checking" ? "loader"
        : "info"
    readonly property color probeTone: probeState === "ok" ? Theme.okText
        : probeState === "partial" ? Theme.warnText
        : probeState === "fail" ? Theme.errorText
        : Theme.textSecondary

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

    onOpened: {
        scheduleProbe()
        // The keyboard starts on the sections, at the open one.
        const open = railItems.itemAt(dialog.section) || aboutItem
        if (open) {
            open.quiet = true
            open.forceActiveFocus()
        }
    }
    function stepSection(index) {
        const item = railItems.itemAt(index)
        if (!item)
            return
        dialog.section = index
        item.forceActiveFocus()
    }

    function loadValues() {
        dialog.aboutToLoad()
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
        loaded = collect()
    }

    // What the fields held when the dialog opened, as save() would send it:
    // while the fields differ from it there is something to save.
    property var loaded: ({})
    readonly property bool edited: JSON.stringify(collect()) !== JSON.stringify(loaded)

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
            // The console the list chose is not an edit of this dialog's.
            dialog.loaded = Object.assign({}, dialog.loaded, {
                "consoleName": nameField.text,
                "consoleAddress": addressField.text,
                "ftpPort": dialog.collect().ftpPort,
                "installerPort": dialog.collect().installerPort
            })
        }
    }

    function save() {
        app.applySettings(collect())
        close()
    }

    function collect() {
        return {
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
        }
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

    // ── The pieces every section is made of.

    // A slim rail in the right margin of what scrolls, in sight whenever there
    // is more below, not only while scrolling.
    component SlimScrollBar: ScrollBar {
        id: slim
        y: Theme.space2
        padding: 0
        contentItem: Rectangle {
            implicitWidth: slim.hovered || slim.pressed ? Theme.space2 - 2 : Theme.space1
            radius: Theme.corner(width)
            // Nothing to scroll: no rail.
            visible: slim.size < 1.0 && (slim.policy === ScrollBar.AlwaysOn || slim.active)
            color: slim.pressed ? Theme.textSecondary : Theme.strokeControl
        }
        background: Item {}
    }

    // One section: its title and what it is for, then its groups, scrolling
    // on its own. (`eyebrow` is kept for the pages that set it, not shown.)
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
        contentHeight: pageColumn.implicitHeight + Theme.space6 + Theme.space10
        ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
        ScrollBar.vertical: SlimScrollBar {
            parent: page
            x: page.width - width - Theme.space2
            height: Math.max(0, page.height - 2 * Theme.space2)
            policy: page.contentHeight > page.height ? ScrollBar.AlwaysOn : ScrollBar.AlwaysOff
        }

        ColumnLayout {
            id: pageColumn
            x: Theme.space8
            y: Theme.space6
            // Never narrower than a row needs: a page not shown yet can be
            // laid out at almost no width, where its wrapped words grow taller
            // with every pass and the layouts never settle (a polish loop).
            width: Math.max(page.availableWidth - 2 * Theme.space8, 320)
            spacing: 0

            Text {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                visible: page.title.length > 0
                text: page.title
                // A section is a place: where the theme titles places in its own way, as a page.
                color: Theme.titleText
                font: Theme.marks ? Theme.typeTitle : Theme.typeConsoleKind
                elide: Text.ElideRight
                Accessible.role: Accessible.Heading
                Accessible.name: text
            }
            Text {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                Layout.topMargin: Theme.space2
                visible: page.subtitle.length > 0
                text: page.subtitle
                color: Theme.textSecondary
                font: Theme.typeBody
                wrapMode: Text.WordWrap
            }
        }
    }

    // A group's label over its card, with the group's own action on the
    // right where it has one (a chip).
    component GroupTitle: Item {
        id: groupTitle
        property string text: ""
        default property alias actions: groupActions.data
        Layout.fillWidth: true
        Layout.topMargin: Theme.space6
        Layout.bottomMargin: Theme.space2
        implicitHeight: Math.max(groupLabel.implicitHeight, groupActions.implicitHeight)
        Eyebrow {
            id: groupLabel
            anchors.left: parent.left
            anchors.right: groupActions.left
            anchors.rightMargin: Theme.space4
            anchors.verticalCenter: parent.verticalCenter
            text: groupTitle.text
        }
        RowLayout {
            id: groupActions
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            spacing: Theme.space2
        }
    }

    // A few related settings on one card, a divider between each row. The
    // rows keep the card's padding on both sides.
    component SettingsGroup: Plate {
        default property alias content: groupColumn.data
        Layout.fillWidth: true
        implicitHeight: groupColumn.implicitHeight
        ColumnLayout {
            id: groupColumn
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.leftMargin: Theme.cardPadding
            anchors.rightMargin: Theme.cardPadding
            spacing: 0
        }
    }

    // The divider over a row of a card, across the card's whole width; left
    // out on the first row.
    component RowDivider: Rectangle {
        visible: parent.y > 1
        x: -Theme.cardPadding
        width: parent.width + 2 * Theme.cardPadding
        height: Theme.hairline
        color: Theme.divider
    }

    // One setting: what it is and what it does on the left, its control on
    // the right, on the card's right edge. `stacked`: a wide control (a
    // folder and its buttons) on a line of its own under the words.
    component SettingRow: Item {
        id: setting
        property string label: ""
        property string description: ""
        property color labelColor: Theme.textPrimary
        // The control's column; 0 lets it take what it needs.
        property int controlWidth: dialog.fieldWidth
        property bool stacked: false
        // A click on the words does what a click on the control does.
        signal labelClicked()
        property bool labelClickable: false
        default property alias control: slot.data

        Layout.fillWidth: true
        implicitHeight: Math.max(Theme.rowHeightTwoLine,
                                 (stacked ? words.implicitHeight + Theme.space2 + slot.implicitHeight
                                          : Math.max(words.implicitHeight, slot.implicitHeight))
                                 + 2 * Theme.space2)

        RowDivider {}

        ColumnLayout {
            id: words
            x: 0
            y: setting.stacked ? Theme.space2
                               : Math.round((setting.height - implicitHeight) / 2)
            width: setting.stacked ? setting.width
                                   : Math.max(0, setting.width - (slot.implicitWidth > 0 ? slot.width + Theme.space4 : 0))
            spacing: 2
            Text {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                visible: text.length > 0
                text: setting.label
                color: setting.enabled ? setting.labelColor : Theme.textDisabled
                font: Theme.typeBodyStrong
                // A file's name on the console may be one long word, or look like markup.
                wrapMode: Text.Wrap
            }
            Text {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                visible: text.length > 0
                text: setting.description
                color: Theme.textSecondary
                font: Theme.typeCaption
                // A folder's path has no spaces to break at.
                wrapMode: Text.WrapAtWordBoundaryOrAnywhere
            }
        }

        RowLayout {
            id: slot
            readonly property real natural: implicitWidth
            x: setting.width - width
            y: setting.stacked ? words.y + words.implicitHeight + Theme.space2
                               : Math.round((setting.height - height) / 2)
            width: setting.stacked ? setting.width
                 : setting.controlWidth > 0 ? Math.min(setting.controlWidth, setting.width)
                 : Math.min(natural, setting.width)
            height: implicitHeight
            spacing: Theme.space2
        }

        // Over the words only: the control takes its own clicks.
        MouseArea {
            x: words.x
            y: words.y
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

    // A choice of a few, in one click: a segmented control on the row.
    component ChoiceRow: SettingRow {
        id: choiceRow
        property alias model: choice.model
        property alias currentIndex: choice.currentIndex
        property alias asIs: choice.asIs
        signal activated(int index)
        controlWidth: 0
        SegmentedControl {
            id: choice
            Accessible.name: choiceRow.label
            onActivated: (index) => choiceRow.activated(index)
        }
    }

    // One entry of the sections, as in the window's navigation: the open one
    // on the selection fill with the azure mark, the others brighten under
    // the mouse.
    component RailItem: Item {
        id: railItem
        property string iconName: ""
        property string text: ""
        property bool selected: false
        property bool spinning: false
        // Given the focus as the dialog opens: no ring until a key is used.
        property bool quiet: false
        signal clicked()

        width: parent ? parent.width : 0
        implicitHeight: Theme.navItemHeight
        Accessible.role: Accessible.Button
        Accessible.name: text
        Accessible.onPressAction: railItem.clicked()
        activeFocusOnTab: visible
        Keys.onReturnPressed: railItem.clicked()
        Keys.onEnterPressed: railItem.clicked()
        Keys.onSpacePressed: railItem.clicked()
        Keys.onPressed: (event) => { railItem.quiet = false; event.accepted = false }
        onActiveFocusChanged: if (!activeFocus) quiet = false

        Rectangle {
            anchors.fill: parent
            radius: Theme.corner(height)
            color: railItem.selected ? Theme.selectionFill
                 : railMouse.containsMouse ? Theme.hoverFill : "transparent"
            Rectangle {
                visible: railItem.selected
                x: Math.floor((Theme.space4 - width) / 2)
                anchors.verticalCenter: parent.verticalCenter
                width: Theme.markWidth
                height: Theme.space4
                radius: Theme.corner(width)
                color: Theme.accent
            }
        }
        Icon {
            id: railGlyph
            x: Theme.space4
            anchors.verticalCenter: parent.verticalCenter
            name: railItem.iconName
            size: Theme.iconNav
            spinning: railItem.spinning
            color: railItem.selected ? Theme.accent
                 : railMouse.containsMouse ? Theme.textPrimary : Theme.textSecondary
        }
        ElideText {
            anchors.left: railGlyph.right
            anchors.leftMargin: Theme.space3
            anchors.right: parent.right
            anchors.rightMargin: Theme.space3
            anchors.verticalCenter: parent.verticalCenter
            text: railItem.text
            color: railItem.selected ? Theme.selectionText
                 : railMouse.containsMouse ? Theme.textPrimary : Theme.textSecondary
            font: Theme.typeLabelAsIs
        }
        MouseArea {
            id: railMouse
            anchors.fill: parent
            hoverEnabled: true
            cursorShape: Qt.PointingHandCursor
            onClicked: railItem.clicked()
        }
        FocusRing {
            gap: 0
            visible: railItem.activeFocus && !railItem.quiet
        }
    }

    // A field for a number, an address or a path: in the mono, as every
    // technical value in the app.
    component MonoField: StyledField {
        mono: true
    }

    // Save and Cancel as today (a section applies at once only where it
    // says so); Storage and About have nothing to save, so with nothing edited
    // they only close.
    footer: GlassDialog.Footer {
        leading: StyledButton {
            subtle: true
            text: qsTr("Prepare the console…")
            iconName: "sparkles"
            ToolTip.visible: hovered
            ToolTip.delay: Theme.tooltipDelay
            ToolTip.text: qsTr("See what the console in use is ready for, and what is missing")
            onClicked: dialog.prepareConsole()
        }
        StyledButton {
            visible: dialog.section < 6 || dialog.edited
            text: qsTr("Cancel")
            onClicked: dialog.close()
        }
        StyledButton {
            visible: dialog.section < 6 || dialog.edited
            text: qsTr("Save")
            primary: true
            onClicked: dialog.save()
        }
        StyledButton {
            visible: dialog.section >= 6 && !dialog.edited
            text: qsTr("Close")
            onClicked: dialog.close()
        }
    }

    contentItem: Item {
        // Under the header, a divider across the sheet.
        EngravedRule {
            id: headRule
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
        }

        RowLayout {
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: headRule.bottom
            anchors.bottom: parent.bottom
            spacing: 0

            // ── The sections, on the left, a divider on their right.
            Item {
                Layout.fillHeight: true
                Layout.preferredWidth: Theme.settingsNavWidth

                Rectangle {
                    anchors.right: parent.right
                    width: Theme.hairline
                    height: parent.height
                    color: Theme.divider
                }

                // Scrolls when the window is too low for all of it.
                Flickable {
                    id: railView
                    anchors.fill: parent
                    contentHeight: railColumn.height + 2 * Theme.space4
                    clip: true
                    interactive: contentHeight > height
                    boundsBehavior: Flickable.StopAtBounds
                    ScrollBar.vertical: SlimScrollBar {
                        parent: railView
                        x: railView.width - width - Theme.space1
                        height: Math.max(0, railView.height - 2 * Theme.space2)
                        policy: railView.interactive ? ScrollBar.AlwaysOn : ScrollBar.AlwaysOff
                    }

                    // What the keyboard is on stays in sight.
                    readonly property Item focused: Window.activeFocusItem
                    onFocusedChanged: {
                        let up = focused
                        while (up && up !== railColumn)
                            up = up.parent
                        if (!up)
                            return
                        const at = focused.mapToItem(railColumn, 0, 0).y
                        contentY = Math.max(at + focused.height + 2 * Theme.space4 - height, Math.min(contentY, at))
                    }

                    ColumnLayout {
                        id: railColumn
                        x: Theme.space3
                        y: Theme.space4
                        width: railView.width - 2 * Theme.space3
                        spacing: 0

                        Column {
                            Layout.fillWidth: true
                            spacing: Theme.space1

                            Repeater {
                                id: railItems
                                model: [
                                    { icon: "monitor", label: qsTr("Consoles") },
                                    { icon: "id-card", label: qsTr("Account IDs (PSN)") },
                                    { icon: "link", label: qsTr("Console in use") },
                                    { icon: "play", label: qsTr("Remote Play") },
                                    { icon: "palette", label: qsTr("Appearance") },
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
                                    // Up and Down go through the sections, as in a list.
                                    Keys.onUpPressed: dialog.stepSection(index - 1)
                                    Keys.onDownPressed: dialog.stepSection(index + 1)
                                }
                            }
                        }

                        EngravedRule {
                            Layout.fillWidth: true
                            Layout.topMargin: Theme.space2
                            Layout.bottomMargin: Theme.space2
                            Layout.leftMargin: Theme.space2
                            Layout.rightMargin: Theme.space2
                        }

                        Column {
                            Layout.fillWidth: true
                            spacing: Theme.space1

                            // Not a section: looks for a new version straight away, on
                            // the repository and channel set under General, and says
                            // how it went.
                            RailItem {
                                readonly property bool busy: app.updateState === "checking"
                                                             || app.updateState === "downloading"
                                iconName: "download"
                                text: qsTr("Update check")
                                spinning: busy
                                onClicked: dialog.checkUpdatesNow()
                            }

                            // About OrbisLink: a section of its own, opened here like
                            // the others.
                            RailItem {
                                id: aboutItem
                                iconName: "info"
                                text: qsTr("About OrbisLink")
                                selected: dialog.section === 7
                                onClicked: dialog.section = 7
                            }
                        }

                        Text {
                            textFormat: Text.PlainText
                            Layout.fillWidth: true
                            Layout.topMargin: Theme.space2
                            leftPadding: Theme.space4
                            rightPadding: Theme.space1
                            visible: app.updateMessage.length > 0
                            wrapMode: Text.WordWrap
                            maximumLineCount: 3
                            elide: Text.ElideRight
                            text: app.updateMessage
                            color: app.updateState === "error" ? Theme.errorText
                                 : app.updateState === "available" ? Theme.okText
                                 : Theme.textSecondary
                            font: Theme.typeCaption
                        }
                    }
                }
            }

            // ── The open section, on the right.
            PageStack {
                Layout.fillWidth: true
                Layout.fillHeight: true
                currentIndex: dialog.section

                SettingsPage {
                    eyebrow: qsTr("Network")
                    title: qsTr("Consoles")
                    subtitle: qsTr("The consoles this PC knows, and how the one in use answers. Its address and "
                                   + "ports are under Console in use.")
                    ConsoleManager { objectName: "consoleManager"; Layout.fillWidth: true }
                }

                SettingsPage {
                    eyebrow: qsTr("Accounts")
                    title: qsTr("Account IDs (PSN)")
                    subtitle: qsTr("The PSN Account IDs saved on this PC. Each one registers on a console by "
                                   + "itself and has its own Remote Play PIN; with two or more, connecting asks "
                                   + "which one to use.")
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
                                ToolTip.delay: Theme.tooltipDelay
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
                            controlWidth: dialog.numberWidth
                            MonoField {
                                id: ftpPortField
                                Layout.fillWidth: true
                                onTextChanged: dialog.scheduleProbe()
                            }
                        }
                        SettingRow {
                            label: qsTr("Installer port")
                            description: qsTr("nexHEN on a PS5: 9090")
                            controlWidth: dialog.numberWidth
                            MonoField {
                                id: installerPortField
                                Layout.fillWidth: true
                                onTextChanged: dialog.scheduleProbe()
                            }
                        }
                        SettingRow {
                            label: qsTr("Files at the same time")
                            description: filesAtOnce.note
                            controlWidth: dialog.numberWidth
                            FilesAtOnceCombo { id: filesAtOnce; Layout.fillWidth: true }
                        }

                        // Result of the automatic check, with no button at all.
                        Item {
                            id: probeRow
                            Layout.fillWidth: true
                            implicitHeight: Math.max(Theme.rowHeight, probeColumn.implicitHeight + 2 * Theme.space3)
                            RowDivider {}

                            ColumnLayout {
                                id: probeColumn
                                anchors.left: parent.left
                                anchors.right: parent.right
                                anchors.verticalCenter: parent.verticalCenter
                                spacing: Theme.space2

                                RowLayout {
                                    Layout.fillWidth: true
                                    spacing: Theme.space2
                                    Icon {
                                        Layout.alignment: Qt.AlignTop
                                        Layout.topMargin: 2
                                        name: dialog.probeIcon
                                        size: Theme.iconControl
                                        spinning: dialog.probeState === "checking"
                                        color: dialog.probeTone
                                    }
                                    Text {
                                        textFormat: Text.PlainText
                                        objectName: "probeText"
                                        Layout.fillWidth: true
                                        text: dialog.probeText
                                        color: dialog.probeTone
                                        font: Theme.typeBody
                                        wrapMode: Text.WordWrap
                                    }
                                }

                                // FTP was found, but on another port than the one typed.
                                RowLayout {
                                    Layout.fillWidth: true
                                    Layout.leftMargin: Theme.iconControl + Theme.space2
                                    visible: dialog.probeOtherFtpPort > 0
                                    spacing: Theme.space2

                                    Text {
                                        textFormat: Text.PlainText
                                        Layout.fillWidth: true
                                        text: qsTr("FTP answers on port %1, not on %2.")
                                            .arg(dialog.probeOtherFtpPort).arg(dialog.typedFtpPort())
                                        color: Theme.textSecondary
                                        font: Theme.typeCaption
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
                        ChoiceRow {
                            id: modeBox
                            label: qsTr("Default mode")
                            model: [qsTr("Direct install"), qsTr("FTP upload")]
                        }
                        SettingRow {
                            label: qsTr("FTP folder")
                            MonoField { id: uploadDirField; objectName: "settingsUploadDir"; Layout.fillWidth: true }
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
                            controlWidth: dialog.numberWidth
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
                        readonly property string code: ready ? webRemote.urlCode : ""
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
                            labelColor: Theme.errorText
                            controlWidth: 0
                        }
                        SettingRow {
                            visible: phoneGroup.ready && webRemote.running
                            label: qsTr("Address")
                            description: phoneGroup.code.length > 0
                                         ? qsTr("Open it in the phone's browser, or point the phone's camera at the code.")
                                         : qsTr("No phone can open this address now. Check this PC's network connection.")
                            controlWidth: 0
                            ColumnLayout {
                                spacing: Theme.space2
                                Text {
                                    textFormat: Text.PlainText
                                    Layout.alignment: Qt.AlignRight
                                    text: phoneGroup.ready ? webRemote.url : ""
                                    color: Theme.textPrimary
                                    font: Theme.typeMono
                                }
                                StyledButton {
                                    Layout.alignment: Qt.AlignRight
                                    text: qsTr("Copy")
                                    iconName: "copy"
                                    onClicked: app.copyToClipboard(webRemote.url)
                                }
                            }
                            Rectangle {
                                visible: phoneGroup.code.length > 0
                                implicitWidth: urlCode.width + 2 * Theme.space1
                                implicitHeight: urlCode.height + 2 * Theme.space1
                                radius: Theme.radiusRow
                                color: Theme.qrTile
                                Image {
                                    id: urlCode
                                    // A whole number of the screen's pixels for each module.
                                    readonly property real module: Math.round(5 * Theme.dpr) / Theme.dpr
                                    anchors.centerIn: parent
                                    width: implicitWidth * module
                                    height: implicitHeight * module
                                    objectName: "qrCode"
                                    source: phoneGroup.code
                                    smooth: false
                                    Accessible.role: Accessible.Graphic
                                    Accessible.name: qsTr("QR code that opens %1").arg(phoneGroup.ready ? webRemote.url : "")
                                }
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
                                color: Theme.textPrimary
                                font.family: Theme.fontMono
                                font.pixelSize: Theme.typeCardTitle.pixelSize
                                font.weight: Font.DemiBold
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
                            controlWidth: dialog.numberWidth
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
                            label: qsTr("Resolution")
                            // "1080p — PS4 Pro and PS5 only" whole, in both languages.
                            controlWidth: Theme.settingsWideFieldWidth
                            description: qsTr("These three only take effect from the next connection: the video "
                                              + "profile is agreed with the console when the session starts. "
                                              + "During the stream, the bar at the bottom shows what is actually "
                                              + "arriving.")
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
                        }
                        ChoiceRow {
                            id: fpsBox
                            label: qsTr("Frame rate")
                            asIs: true // units
                            model: ["60 fps", "30 fps"]
                        }
                        SettingRow {
                            label: qsTr("Bitrate")
                            controlWidth: dialog.numberWidth + Theme.space10 + Theme.space4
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
                            StyledField {
                                id: pcNameField
                                readonly property bool ok: !dialog.canTransfer || transfer.pcNameOk(text.trim())
                                Layout.fillWidth: true
                                error: !ok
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
                            stacked: true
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
                        Layout.topMargin: Theme.space4
                        spacing: Theme.space2
                        Icon {
                            Layout.alignment: Qt.AlignTop
                            Layout.topMargin: 2
                            name: "id-card"
                            size: Theme.iconInline
                            color: Theme.textSecondary
                        }
                        Text {
                            textFormat: Text.PlainText
                            Layout.fillWidth: true
                            text: qsTr("The Account ID each console registers with is chosen in Consoles (Edit), "
                                       + "from the ones saved in Account IDs.")
                            color: Theme.textSecondary
                            font: Theme.typeCaption
                            wrapMode: Text.WordWrap
                        }
                    }
                }

                SettingsPage {
                    id: lookPage
                    eyebrow: qsTr("Appearance")
                    title: qsTr("Appearance")
                    subtitle: qsTr("The theme, what is behind the panes, and the colours on top. Everything "
                                   + "changes at once; a look can be saved to come back to.")

                    // No further than it takes, and again until the page has its final
                    // layout, unless the person scrolls meanwhile.
                    function bringIntoView(item) {
                        settling.item = item
                        settling.from = settling.at = contentItem.contentY
                        settling.left = 12
                        settling.restart()
                    }
                    Timer {
                        id: settling
                        property Item item: null
                        property real from: 0
                        property real at: 0
                        property int left: 0
                        interval: 50
                        repeat: true
                        onTriggered: {
                            const flick = lookPage.contentItem
                            if (left-- <= 0 || Math.abs(flick.contentY - at) > 1)
                                return stop()
                            const top = item.mapToItem(flick.contentItem, 0, 0).y
                            const end = Math.min(top + item.height + 2 * Theme.space10, flick.contentHeight)
                            at = Math.max(0, Math.min(top, Math.max(from, end - flick.height)))
                            flick.contentY = at
                        }
                    }

                    // The colours one can change; everything else is made from them.
                    // `key` is the saved name, `token` the Theme colour it sets when they differ.
                    readonly property var colourKeys: [
                        { key: "accent", label: qsTr("Accent"),
                          hint: qsTr("Buttons, selection, links and the console in use") },
                        { key: "hen", token: "henIcon", label: qsTr("Jailbreak"),
                          hint: qsTr("GoldHEN, etaHEN, HEN: the console chip, badges and cards") },
                        { key: "ok", label: qsTr("Available"),
                          hint: qsTr("Services that answer, finished tasks") },
                        { key: "warn", label: qsTr("Checking"),
                          hint: qsTr("Services being checked, warnings") },
                        { key: "error", label: qsTr("Error"),
                          hint: qsTr("Errors, services that do not answer") },
                        { key: "background", token: "backdropBase", label: qsTr("Window background"), hint: "" },
                        { key: "panel", token: "surfaceBase", label: qsTr("Panels"),
                          hint: qsTr("The navigation, the side panels, dialogs and plates") },
                        { key: "text", token: "textPrimary", label: qsTr("Text"), hint: "" }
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

                    // ── The theme: the same choice as at the foot of the
                    // navigation, each card with a small picture of it.
                    GroupTitle { text: qsTr("Theme") }
                    GridLayout {
                        Layout.fillWidth: true
                        columns: 3
                        columnSpacing: Theme.space3
                        rowSpacing: Theme.space3
                        Repeater {
                            model: [
                                { name: "dark", label: qsTr("Graphite"), hint: qsTr("Quiet grey, still") },
                                { name: "orbit-indigo", label: qsTr("Orbit · Indigo"),
                                  hint: qsTr("The moving scene, in the logo's colours") },
                                { name: "orbit-graphite", label: qsTr("Orbit · Graphite"),
                                  hint: qsTr("The same scene in grey") },
                                { name: "glass", label: qsTr("Glass"), hint: qsTr("The room behind frosted panes") },
                                { name: "light", label: qsTr("Light"), hint: qsTr("Lavender paper, ink text") },
                                { name: "tactical", label: qsTr("Tactical"), hint: qsTr("Amber lines on black, a control room") },
                                { name: "ember", label: qsTr("Ember"), hint: qsTr("A bonfire drawn with letters") },
                                { name: "bloom", label: qsTr("Bloom"), hint: qsTr("A rose drawn with letters") },
                                { name: "custom", label: qsTr("Custom"), hint: qsTr("Your colours over any of these") }
                            ]
                            delegate: Plate {
                                id: themeCard
                                required property var modelData
                                readonly property bool custom: modelData.name === "custom"
                                // Each theme is drawn from its own tokens (not the
                                // theme in use); the custom look from the colours in use.
                                readonly property var tk: Theme.tokensOf(custom ? Theme.name : modelData.name)
                                // Square in a square theme, whatever the theme in use.
                                readonly property bool ownShape: Theme.accentLabels || tk.accentLabels
                                readonly property real boxRadius: ownShape ? tk.radiusRow : Theme.radiusRow
                                readonly property real cornerShare: ownShape ? tk.cornerShare : Theme.cornerShare
                                readonly property bool chosen: custom ? app.customLook
                                                               : Theme.name === modelData.name && !app.customLook
                                function choose() {
                                    // A plain theme sets the custom colours aside; the
                                    // custom look brings them back (the colours below
                                    // are where one is made).
                                    if (custom)
                                        app.applyCustomLook()
                                    else
                                        app.setTheme(modelData.name)
                                    Qt.callLater(lookPage.bringIntoView, themeCard)
                                }
                                // In sight with the start of what comes after it, when the
                                // page opens and after a choice; what is already is not moved.
                                readonly property bool laidOut: lookPage.visible && height > 0 && lookPage.height > 0
                                onLaidOutChanged: if (laidOut && chosen) Qt.callLater(lookPage.bringIntoView, themeCard)
                                Layout.fillWidth: true
                                Layout.fillHeight: true
                                Layout.preferredWidth: 1
                                implicitHeight: themeColumn.implicitHeight + Theme.space2 + Theme.space3
                                selected: chosen
                                hoverable: !chosen
                                activeFocusOnTab: true
                                Keys.onSpacePressed: choose()
                                Keys.onReturnPressed: choose()
                                Keys.onEnterPressed: choose()
                                Accessible.role: Accessible.RadioButton
                                Accessible.name: modelData.label
                                Accessible.description: modelData.hint
                                Accessible.checked: chosen
                                Accessible.onPressAction: choose()

                                ColumnLayout {
                                    id: themeColumn
                                    x: Theme.space2
                                    y: Theme.space2
                                    width: parent.width - 2 * Theme.space2
                                    spacing: Theme.space2

                                    // A small window of that theme: its backdrop, the
                                    // sidebar and a pane, a line of text and its primary.
                                    Rectangle {
                                        id: thumb
                                        Layout.fillWidth: true
                                        Layout.preferredHeight: Theme.previewHeight
                                        radius: themeCard.boxRadius
                                        color: themeCard.custom ? Theme.backdropBase : themeCard.tk.backdropBase
                                        Image {
                                            anchors.fill: parent
                                            visible: !themeCard.custom
                                            source: visible ? "qrc:/icons/thumbs/" + themeCard.modelData.name + ".png" : ""
                                            sourceSize.width: Theme.previewSourceWidth
                                            fillMode: Image.Stretch
                                            smooth: true
                                            asynchronous: true
                                        }
                                        Rectangle {
                                            x: Theme.space2
                                            y: Theme.space2
                                            width: Theme.space8
                                            height: parent.height - 2 * Theme.space2
                                            radius: themeCard.boxRadius / 2
                                            color: themeCard.custom ? Theme.surfaceChrome : themeCard.tk.surfaceChrome
                                            opacity: Theme.previewPaneOpacity
                                        }
                                        Rectangle {
                                            id: thumbPane
                                            x: Theme.space8 + Theme.space4
                                            y: Theme.space2
                                            width: parent.width - x - Theme.space2
                                            height: parent.height - 2 * Theme.space2
                                            radius: themeCard.boxRadius / 2
                                            color: themeCard.custom ? Theme.surfaceChrome : themeCard.tk.surfaceChrome
                                            // The scene stands on the page, so it is seen through it.
                                            opacity: themeCard.tk.scene.length > 0 ? Theme.standbyAlpha : Theme.previewPaneOpacity
                                        }
                                        Rectangle {
                                            x: thumbPane.x + Theme.space2
                                            y: thumbPane.y + Theme.space2
                                            width: Math.min(Theme.space10 + Theme.space1, thumbPane.width - 2 * Theme.space2)
                                            height: Theme.space1
                                            radius: height * themeCard.cornerShare
                                            color: themeCard.custom ? Theme.textPrimary : themeCard.tk.textPrimary
                                        }
                                        Rectangle {
                                            x: thumbPane.x + thumbPane.width - width - Theme.space2
                                            y: thumbPane.y + thumbPane.height - height - Theme.space2
                                            width: Theme.space8
                                            height: Theme.space3
                                            radius: height * themeCard.cornerShare
                                            color: themeCard.custom ? Theme.buttonPrimaryFill : themeCard.tk.buttonPrimaryFill
                                        }
                                        // The custom look's colours, at a glance.
                                        Row {
                                            visible: themeCard.custom
                                            x: thumbPane.x + thumbPane.width - width - Theme.space2
                                            y: thumbPane.y + Theme.space2
                                            spacing: Theme.space1
                                            Repeater {
                                                model: [Theme.accent, Theme.henIcon, Theme.ok]
                                                Rectangle {
                                                    required property color modelData
                                                    width: Theme.space3
                                                    height: width
                                                    radius: width * themeCard.cornerShare
                                                    color: modelData
                                                }
                                            }
                                        }
                                    }

                                    // On the preview's left edge.
                                    ColumnLayout {
                                        Layout.fillWidth: true
                                        spacing: 0
                                        RowLayout {
                                            Layout.fillWidth: true
                                            spacing: Theme.space2
                                            Icon {
                                                visible: themeCard.chosen
                                                name: "check-circle"
                                                size: Theme.iconInline
                                                color: Theme.selectionText
                                            }
                                            ElideText {
                                                Layout.fillWidth: true
                                                text: themeCard.modelData.label
                                                color: themeCard.chosen ? Theme.selectionText : Theme.textPrimary
                                                font: Theme.typeBodyStrong
                                            }
                                        }
                                        Text {
                                            textFormat: Text.PlainText
                                            Layout.fillWidth: true
                                            text: themeCard.modelData.hint
                                            color: Theme.textSecondary
                                            font: Theme.typeCaption
                                            wrapMode: Text.WordWrap
                                        }
                                    }
                                }
                                MouseArea {
                                    id: themeArea
                                    anchors.fill: parent
                                    hoverEnabled: true
                                    cursorShape: Qt.PointingHandCursor
                                    onClicked: themeCard.choose()
                                }
                                FocusRing {
                                    visible: themeCard.activeFocus
                                    radius: Theme.around(themeCard.radius, gap)
                                }
                            }
                        }
                    }

                    // ── The scene drawn with letters, in the themes that have one.
                    GroupTitle { visible: Theme.scene.length > 0; text: qsTr("Scene") }
                    SettingsGroup {
                        visible: Theme.scene.length > 0
                        component SceneRow: ChoiceRow {
                            property string value
                            readonly property var steps: [50, 100, 170]
                            currentIndex: app.scene[value] < 75 ? 0 : app.scene[value] > 135 ? 2 : 1
                            onActivated: (index) => app.setScene(value, steps[index])
                        }
                        SwitchRow {
                            label: qsTr("Show the scene")
                            description: qsTr("On the consoles page and on empty pages. It rests during Remote Play, "
                                              + "while the window is in the background and when Motion is not Full.")
                            checked: app.scene.shown
                            onCheckedChanged: app.setScene("shown", checked)
                        }
                        SceneRow {
                            enabled: app.scene.shown
                            label: Theme.scene === "bonfire" ? qsTr("Sparks") : qsTr("Loose letters")
                            value: "sparks"
                            model: [qsTr("Few"), qsTr("Normal"), qsTr("Many")]
                        }
                        SceneRow {
                            enabled: app.scene.shown
                            label: qsTr("Glow")
                            value: "glow"
                            model: [qsTr("Soft"), qsTr("Normal"), qsTr("Strong")]
                        }
                        SceneRow {
                            enabled: app.scene.shown
                            label: qsTr("Speed")
                            value: "speed"
                            model: [qsTr("Calm"), qsTr("Normal"), qsTr("Lively")]
                        }
                        SwitchRow {
                            enabled: app.scene.shown
                            label: qsTr("Lighter drawing")
                            description: qsTr("Larger letters and fewer pictures a second, for a slow computer. "
                                              + "The app also does this by itself when it has to.")
                            checked: app.scene.light
                            onCheckedChanged: app.setScene("light", checked)
                        }
                    }

                    // ── Behind the panes: what each theme can show there.
                    // Orbit's background is its scene, chosen with the theme.
                    GroupTitle { text: qsTr("Background") }
                    SettingsGroup {
                        visible: !Theme.orbit
                        SettingRow {
                            readonly property bool custom: app.backgroundUrl.length > 0
                            label: qsTr("Picture")
                            description: custom
                                         ? qsTr("Yours, out of focus behind the panes.")
                                         : Theme.glass
                                           ? qsTr("The theme's own room. Choose a picture of your own to put behind the panes.")
                                           : qsTr("The theme's own, and still. Choose a picture of your own to put behind the panes.")
                            controlWidth: 0

                            // What is behind the panes now, in small.
                            Rectangle {
                                Layout.preferredWidth: Theme.space12 + Theme.space4
                                Layout.preferredHeight: Theme.controlHeight
                                radius: Theme.radiusRow
                                color: Theme.surfaceSunken
                                border.width: Theme.hairline
                                border.color: Theme.strokeSubtle
                                Image {
                                    anchors.fill: parent
                                    anchors.margins: 2
                                    source: app.backgroundUrl.length > 0 ? app.backgroundUrl : Theme.backdropPicture
                                    sourceSize.width: 128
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
                                Accessible.name: qsTr("Back to the theme's picture")
                                ToolTip.visible: hovered
                                ToolTip.delay: Theme.tooltipDelay
                                ToolTip.text: qsTr("Back to the theme's picture")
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
                                    y: blurSlider.topPadding + Math.round((blurSlider.availableHeight - height) / 2)
                                    width: blurSlider.availableWidth
                                    height: Theme.space1 + 2
                                    radius: Theme.corner(height)
                                    color: Theme.trackFill
                                    Rectangle {
                                        width: blurSlider.visualPosition * parent.width
                                        height: parent.height
                                        radius: Theme.corner(height)
                                        color: Theme.progressFill
                                    }
                                }
                                handle: Rectangle {
                                    x: blurSlider.leftPadding + Math.round(blurSlider.visualPosition
                                       * (blurSlider.availableWidth - width))
                                    y: blurSlider.topPadding + Math.round((blurSlider.availableHeight - height) / 2)
                                    width: Theme.space5
                                    height: width
                                    radius: Theme.corner(width)
                                    color: Theme.buttonPrimaryText
                                    border.width: Theme.hairline
                                    border.color: Theme.strokeControl
                                    FocusRing { visible: blurSlider.visualFocus }
                                }
                            }
                            Text {
                                textFormat: Text.PlainText
                                Layout.preferredWidth: Theme.space10
                                horizontalAlignment: Text.AlignRight
                                text: Math.round(blurSlider.value) + "%"
                                color: Theme.textSecondary
                                font: Theme.typeMonoSmall
                            }
                        }
                        // The water light: over the room (Glass) or a picture of one's own.
                        SwitchRow {
                            visible: !Theme.orbit && (Theme.glass || app.backgroundUrl.length > 0)
                            label: qsTr("Water light")
                            description: qsTr("Light moves slowly over the background, as through water — only "
                                              + "under Motion Full. It rests while Remote Play streams and while "
                                              + "the window is in the background.")
                            checked: app.backgroundMotion
                            onCheckedChanged: app.setBackgroundMotion(checked)
                        }
                    }
                    SettingsGroup {
                        SwitchRow {
                            label: qsTr("Light that follows the game")
                            description: qsTr("With Remote Play, a slow light around the panes follows the game's "
                                              + "sound, without flashes. Only under Motion Full, and never over the picture.")
                            checked: app.soundLight
                            onCheckedChanged: app.setSoundLight(checked)
                        }
                    }

                    FileDialog {
                        id: backgroundDialog
                        title: qsTr("Picture for the background")
                        fileMode: FileDialog.OpenFile
                        nameFilters: [qsTr("Pictures (*.jpg *.jpeg *.png *.webp *.bmp)"), qsTr("All files (*)")]
                        onAccepted: app.chooseBackground(selectedFile.toString())
                    }

                    GroupTitle {
                        text: qsTr("Colours")
                        StyledButton {
                            text: qsTr("Theme's colours")
                            chip: true
                            iconName: "rotate-ccw"
                            enabled: Object.keys(app.themeColors).length > 0
                            ToolTip.visible: hovered
                            ToolTip.delay: Theme.tooltipDelay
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
                                    // Kept in its place when hidden: every swatch on one edge.
                                    opacity: colourRow.changed ? 1 : 0
                                    enabled: colourRow.changed
                                    iconName: "rotate-ccw"
                                    Accessible.name: qsTr("Back to the theme's colour")
                                    ToolTip.visible: hovered
                                    ToolTip.delay: Theme.tooltipDelay
                                    ToolTip.text: qsTr("Back to the theme's colour")
                                    onClicked: app.setThemeColor(colourRow.modelData.key, "")
                                }
                                // The swatch: the colour in use and its code; a click opens the picker.
                                Rectangle {
                                    id: swatch
                                    Layout.preferredWidth: Theme.space8 * 4
                                    Layout.preferredHeight: Theme.controlHeight
                                    radius: Theme.corner(height)
                                    color: swatchArea.containsMouse ? Theme.buttonSecondaryFill : Theme.surfaceSunken
                                    border.width: Theme.hairline
                                    border.color: Theme.buttonSecondaryEdge
                                    readonly property color shown: Theme[colourRow.modelData.token || colourRow.modelData.key]
                                    activeFocusOnTab: true
                                    Keys.onSpacePressed: swatchArea.clicked(null)
                                    Keys.onReturnPressed: swatchArea.clicked(null)
                                    Accessible.role: Accessible.Button
                                    Accessible.name: colourRow.modelData.label
                                    Accessible.description: swatchCode.text
                                    Accessible.onPressAction: swatchArea.clicked(null)
                                    Row {
                                        anchors.verticalCenter: parent.verticalCenter
                                        x: Theme.space1 + 2
                                        spacing: Theme.space2
                                        Rectangle {
                                            width: Theme.space6
                                            height: width
                                            radius: Theme.corner(width)
                                            color: swatch.shown
                                            border.width: Theme.hairline
                                            border.color: Theme.strokeControl
                                        }
                                        Text {
                                            id: swatchCode
                                            textFormat: Text.PlainText
                                            anchors.verticalCenter: parent.verticalCenter
                                            text: Theme.withAlpha(swatch.shown, 1).toString().toUpperCase()
                                            color: Theme.textPrimary
                                            font: Theme.typeMonoSmall
                                        }
                                    }
                                    MouseArea {
                                        id: swatchArea
                                        anchors.fill: parent
                                        hoverEnabled: true
                                        cursorShape: Qt.PointingHandCursor
                                        onClicked: {
                                            colourPicker.key = colourRow.modelData.key
                                            colourPicker.load(swatchCode.text)
                                            colourPicker.parent = swatch
                                            colourPicker.x = swatch.width - colourPicker.width
                                            // Below the colour, or above it when the window
                                            // has no room left below.
                                            var below = swatch.mapToItem(null, 0, swatch.height).y
                                            var room = (swatch.Window.height || 0) - below
                                            colourPicker.y = room > colourPicker.implicitHeight + Theme.space4
                                                           ? swatch.height + Theme.space2
                                                           : -colourPicker.implicitHeight - Theme.space2
                                            colourPicker.open()
                                        }
                                    }
                                    FocusRing { visible: swatch.activeFocus }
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
                            Layout.topMargin: Theme.space4
                            Layout.bottomMargin: Theme.space4
                            wrapMode: Text.WordWrap
                            color: Theme.textSecondary
                            font: Theme.typeBody
                            text: qsTr("None yet. Give the look in use a name below to keep it.")
                        }

                        Repeater {
                            model: app.themePresets
                            Item {
                                id: presetRow
                                required property var modelData
                                Layout.fillWidth: true
                                implicitHeight: Theme.rowHeightTwoLine + Theme.space2
                                RowDivider {}
                                RowLayout {
                                    anchors.fill: parent
                                    spacing: Theme.space3
                                    // Its colours at a glance (the theme's own where it kept none).
                                    Row {
                                        spacing: -Theme.space2
                                        Repeater {
                                            model: ["accent", "hen", "background", "panel"]
                                            Rectangle {
                                                required property string modelData
                                                width: Theme.space6
                                                height: width
                                                radius: Theme.corner(width)
                                                color: presetRow.modelData.colors[modelData] || Theme.surfaceSunken
                                                border.width: Theme.swatchRing
                                                border.color: Theme.surfaceRaised
                                            }
                                        }
                                    }
                                    ColumnLayout {
                                        Layout.fillWidth: true
                                        spacing: 2
                                        ElideText {
                                            Layout.fillWidth: true
                                            text: presetRow.modelData.name
                                            color: Theme.textPrimary
                                            font: Theme.typeBodyStrong
                                        }
                                        Text {
                                            textFormat: Text.PlainText
                                            text: presetRow.modelData.theme === "light" ? qsTr("Light theme")
                                                : presetRow.modelData.theme === "glass" ? qsTr("Glass theme")
                                                : qsTr("Dark theme")
                                            color: Theme.textSecondary
                                            font: Theme.typeCaption
                                        }
                                    }
                                    StyledButton {
                                        readonly property bool inUse: app.customLook
                                                                      && app.activePreset === presetRow.modelData.name
                                        text: inUse ? qsTr("In use") : qsTr("Apply")
                                        chip: true
                                        iconName: inUse ? "check" : ""
                                        enabled: !inUse
                                        onClicked: app.applyThemePreset(presetRow.modelData.name)
                                    }
                                    StyledToolButton {
                                        iconName: "trash"
                                        danger: true
                                        Accessible.name: qsTr("Delete this look")
                                        ToolTip.visible: hovered
                                        ToolTip.delay: Theme.tooltipDelay
                                        ToolTip.text: qsTr("Delete this look")
                                        onClicked: app.deleteThemePreset(presetRow.modelData.name)
                                    }
                                }
                            }
                        }

                        Item {
                            Layout.fillWidth: true
                            implicitHeight: Theme.rowHeightTwoLine + Theme.space2
                            RowDivider {}
                            RowLayout {
                                anchors.left: parent.left
                                anchors.right: parent.right
                                anchors.verticalCenter: parent.verticalCenter
                                spacing: Theme.space2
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
                        ChoiceRow {
                            id: languageBox
                            label: qsTr("Language")
                            description: qsTr("Changes the next time the app opens.")
                            model: ["English", "Português"]
                        }
                    }

                    // The one Motion setting (saved as background_animation): it
                    // applies at once, as the theme does.
                    GroupTitle { text: qsTr("Accessibility") }
                    SettingsGroup {
                        ChoiceRow {
                            readonly property var modes: ["on", "reduced", "off"]
                            label: qsTr("Motion")
                            description: qsTr("Every animation in the app, the Orbit scene and the water light. "
                                              + "Reduced keeps short fades and a slower Orbit; Off stops what moves.")
                            model: [qsTr("Full"), qsTr("Reduced"), qsTr("Off")]
                            currentIndex: Math.max(0, modes.indexOf(app.backgroundAnimation))
                            onActivated: (index) => app.setBackgroundAnimation(modes[index])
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
                                placeholderText: qsTr("owner/name")
                            }
                        }
                        ChoiceRow {
                            id: updateChannelBox
                            label: qsTr("Channel")
                            model: [qsTr("Stable"), qsTr("Testing (branch builds)")]
                        }
                        // On the test builds: the stable channel, apart. A newer
                        // stable version is offered here; Switch asks first.
                        SettingRow {
                            id: stableBox
                            readonly property bool fresh: app.stableUpdateVersion.length > 0
                            visible: updateChannelBox.currentIndex === 1
                            label: fresh ? qsTr("STABLE %1").arg(app.stableUpdateVersion) : qsTr("STABLE")
                            labelColor: fresh ? Theme.accentText : Theme.textPrimary
                            description: fresh
                                  ? qsTr("A new stable version is out. Click to leave the test builds "
                                         + "and update to it.")
                                  : qsTr("No stable version newer than this test build. \"Check now\" "
                                         + "looks again.")
                            controlWidth: 0
                            StyledButton {
                                visible: stableBox.fresh
                                text: qsTr("Switch and update")
                                iconName: "download"
                                onClicked: stableConfirm.open()
                            }
                        }
                        SettingRow {
                            label: app.updateMessage.length > 0 ? app.updateMessage : qsTr("Look for a new version now")
                            labelColor: app.updateState === "error" ? Theme.errorText
                                      : app.updateState === "available" ? Theme.okText
                                      : Theme.textPrimary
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
                            labelColor: Theme.warnText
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

                    SettingsGroup {
                        Layout.topMargin: Theme.space6
                        // What there is, or, with nothing to say of it, how the look went.
                        SettingRow {
                            id: storageState
                            objectName: "storageTotal"
                            readonly property string found: leftovers.items.length > 0
                                ? qsTr("%n item(s), %1 in all", "", leftovers.items.length).arg(leftovers.total)
                                : leftovers.busy ? qsTr("Looking on the console…")
                                : leftovers.scanned ? qsTr("Nothing was left on the console.")
                                : app.consoleAddress.length === 0 ? qsTr("No console is in use.") : ""
                            readonly property bool failed: found.length === 0 && leftovers.messageIsError
                            label: found.length > 0 ? found : leftovers.message
                            labelColor: failed ? Theme.errorText : Theme.textPrimary
                            controlWidth: 0
                            Accessible.role: failed ? Accessible.AlertMessage : Accessible.StaticText
                            Accessible.name: label
                            StyledButton {
                                objectName: "storageRefresh"
                                text: qsTr("Look again")
                                iconName: "refresh"
                                enabled: !leftovers.busy && app.consoleAddress.length > 0
                                onClicked: leftovers.refresh()
                            }
                        }
                        SettingRow {
                            visible: leftovers.message.length > 0 && storageState.found.length > 0
                            label: leftovers.message
                            labelColor: leftovers.messageIsError ? Theme.errorText : Theme.textSecondary
                            controlWidth: 0
                            Accessible.role: Accessible.AlertMessage
                            Accessible.name: label
                        }
                    }
                    SettingsGroup {
                        Layout.topMargin: Theme.space4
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
                                    danger: true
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
        }
    }

    // Leaving the test builds for a newer stable version: asked first.
    GlassDialog {
        id: stableConfirm
        size: "small"
        eyebrow: qsTr("Updates")
        title: qsTr("Switch to the stable version %1?").arg(app.stableUpdateVersion)
        contentItem: Text {
            textFormat: Text.PlainText
            wrapMode: Text.WordWrap
            color: Theme.textSecondary
            font: Theme.typeBody
            text: qsTr("The channel becomes Stable and version %1 is offered now. Test builds are not "
                       + "offered any more until you choose Testing again.").arg(app.stableUpdateVersion)
        }
        footer: GlassDialog.Footer {
            StyledButton {
                text: qsTr("Cancel")
                onClicked: stableConfirm.close()
            }
            StyledButton {
                text: qsTr("Switch and update")
                iconName: "download"
                primary: true
                onClicked: {
                    stableConfirm.close()
                    // What the dialog shows follows, so Save keeps the stable channel.
                    updateChannelBox.currentIndex = 0
                    app.switchToStableUpdate()
                }
            }
        }
    }

    ConfirmDialog {
        id: leftoverConfirm
        objectName: "leftoverConfirm"
        heading: qsTr("Delete it from the console?")
        confirmText: qsTr("Delete")
        confirmIcon: "trash"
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
