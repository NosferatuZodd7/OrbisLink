// SPDX-License-Identifier: AGPL-3.0-or-later
//
// First launch: instead of an empty window with red services and no
// explanation, three steps that get the application working.
//
// It appears once. Anyone who wants to see it again has the button in the settings.
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic
import QtQuick.Layouts

GlassDialog {
    id: wizard
    closePolicy: Popup.NoAutoClose

    property int step: 0
    readonly property int steps: 3

    // The same automatic check as in the settings: type the IP and the
    // wizard says whether the console answered, without pressing anything.
    property string probeState: "idle"
    property bool probeFtpOk: false
    property bool probeInstallerOk: false

    readonly property color probeColor: probeState === "ok" ? Theme.ok
        : probeState === "partial" ? Theme.warn
        : probeState === "fail" ? Theme.error
        : probeState === "checking" ? Theme.warn
        : Theme.textSecondary
    readonly property color probeInk: probeState === "ok" ? Theme.okText
        : probeState === "partial" || probeState === "checking" ? Theme.warnText
        : probeState === "fail" ? Theme.errorText
        : Theme.textSecondary

    readonly property string probeText: {
        if (probeState === "checking")
            return qsTr("Checking %1…").arg(addressInput.text.trim())
        if (probeState === "ok")
            return qsTr("Console found — the installer and FTP both answer.")
        if (probeState === "partial") {
            if (probeInstallerOk)
                return qsTr("The remote installer answers, FTP does not — see the next step.")
            return qsTr("FTP answers, the remote installer does not — see the next step.")
        }
        if (probeState === "fail")
            return qsTr("No answer from %1. Check the IP and that the console is on.")
                .arg(addressInput.text.trim())
        return qsTr("Type the address — it is checked on its own.")
    }

    function addressComplete(message) {
        var value = (message || "").trim()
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

    function scheduleCheck() {
        if (!addressComplete(addressInput.text)) {
            probeState = "idle"
            probeTimer.stop()
            return
        }
        probeState = "checking"
        probeTimer.restart()
    }

    Timer {
        id: probeTimer
        interval: 600
        repeat: false
        onTriggered: app.probeConsole(addressInput.text.trim(), 2121, 12800)
    }

    Connections {
        target: app
        function onConsoleProbed(address, ftpOk, installerOk, detail) {
            if (address !== addressInput.text.trim())
                return
            wizard.probeFtpOk = ftpOk
            wizard.probeInstallerOk = installerOk
            wizard.probeState = (ftpOk && installerOk) ? "ok"
                : (ftpOk || installerOk) ? "partial" : "fail"
        }
    }

    function begin() {
        step = 0
        var values = app.settingsMap()
        addressInput.text = values.consoleAddress
        consoleNameField.text = values.consoleName
        accountWizardField.text = values.streamAccountId
        startWizardBox.currentIndex = 0
        var items = app.consoles
        for (var i = 0; i < items.length; ++i)
            if (items[i].active && items[i].startMode === "ftp")
                startWizardBox.currentIndex = 1
        probeState = "idle"
        open()
        scheduleCheck()
    }

    function next() {
        if (step < steps - 1) {
            step++
            return
        }
        save()
        close()
    }

    // Saving closes the wizard for good: from then on it opens from the
    // button in the settings.
    function save() {
        app.applySettings({
            "consoleAddress": addressInput.text.trim(),
            "consoleName": consoleNameField.text.trim().length > 0 ? consoleNameField.text.trim() : "PS4",
            // Stored converted: the console only accepts base64, and this way
            // what is saved is directly usable.
            "streamAccountId": accountWizardField.ok ? accountWizardField.base64
                                                     : accountWizardField.text.trim(),
            "firstRunDone": true
        })
        // The console is in the list now: its preferred start goes with it.
        app.setConsoleStartMode(addressInput.text.trim(),
                                startWizardBox.currentIndex === 1 ? "ftp" : "remoteplay")
    }

    // The names of the three steps, beside their marks in the progress.
    readonly property var stepNames: [qsTr("The console"), qsTr("On the console"), qsTr("Remote Play")]

    header: Item {
        implicitHeight: headColumn.implicitHeight + Theme.dialogPadding + Theme.space4

        ColumnLayout {
            id: headColumn
            x: Theme.dialogPadding
            y: Theme.dialogPadding
            width: parent.width - 2 * Theme.dialogPadding
            spacing: Theme.space5

            RowLayout {
                Layout.fillWidth: true
                spacing: Theme.space3
                Image {
                    Layout.preferredWidth: Theme.iconHero
                    Layout.preferredHeight: Theme.iconHero
                    source: "qrc:/icons/mark.png"
                    sourceSize.width: 2 * Theme.iconHero
                    sourceSize.height: 2 * Theme.iconHero
                    smooth: true
                    mipmap: true
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 0
                    Eyebrow {
                        text: qsTr("First run")
                        color: Theme.textSecondary // as over any dialog's title
                    }
                    ElideText {
                        Layout.fillWidth: true
                        text: qsTr("Welcome to OrbisLink")
                        font: Theme.typeDialogTitle
                    }
                }
            }

            // The way through: a disc for each step, joined by a hairline.
            // The open step's disc is selected, the steps done show a
            // check, those ahead are an outline.
            RowLayout {
                Layout.fillWidth: true
                spacing: 0
                Repeater {
                    model: wizard.steps
                    delegate: RowLayout {
                        id: stepMark
                        required property int index
                        readonly property bool done: index < wizard.step
                        readonly property bool current: index === wizard.step
                        Layout.fillWidth: index < wizard.steps - 1
                        spacing: Theme.space2

                        Rectangle {
                            implicitWidth: Theme.chipHeight
                            implicitHeight: Theme.chipHeight
                            radius: Theme.corner(width)
                            color: stepMark.current ? Theme.selectionFill
                                 : stepMark.done ? Theme.tagFill
                                 : "transparent"
                            border.width: stepMark.current ? 2 * Theme.hairline : Theme.hairline
                            border.color: stepMark.current ? Theme.selectionEdge : Theme.strokeSubtle
                            Behavior on color { ColorAnimation { duration: Theme.normal } }
                            Icon {
                                anchors.centerIn: parent
                                visible: stepMark.done
                                name: "check"
                                size: Theme.iconInline
                                color: Theme.textPrimary
                            }
                            Text {
                                textFormat: Text.PlainText
                                anchors.centerIn: parent
                                visible: !stepMark.done
                                text: stepMark.index + 1
                                color: stepMark.current ? Theme.textPrimary : Theme.textSecondary
                                font: Theme.typeChip
                            }
                        }
                        Text {
                            textFormat: Text.PlainText
                            text: wizard.stepNames[stepMark.index]
                            color: stepMark.current || stepMark.done ? Theme.textPrimary : Theme.textSecondary
                            font: stepMark.current ? Theme.typeBodyStrong : Theme.typeBody
                        }
                        Rectangle {
                            visible: stepMark.index < wizard.steps - 1
                            Layout.fillWidth: true
                            Layout.leftMargin: Theme.space1
                            Layout.rightMargin: Theme.space3
                            Layout.preferredHeight: Theme.hairline
                            color: stepMark.done ? Theme.strokeControl : Theme.divider
                            Behavior on color { ColorAnimation { duration: Theme.normal } }
                        }
                    }
                }
            }
        }

        EngravedRule {
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: parent.bottom
        }
    }

    footer: GlassDialog.Footer {
        leading: StyledButton {
            subtle: true
            text: qsTr("Skip")
            onClicked: { wizard.save(); wizard.close() }
        }
        StyledButton {
            text: qsTr("Back")
            iconName: "chevron-left"
            enabled: wizard.step > 0
            onClicked: wizard.step--
        }
        StyledButton {
            text: wizard.step === wizard.steps - 1 ? qsTr("Start") : qsTr("Next")
            primary: true
            onClicked: wizard.next()
        }
    }

    // The head of a step: which one it is and, in bold, what it is about.
    component StepHead: ColumnLayout {
        id: stepHead
        property int number: 1
        property string title: ""
        Layout.fillWidth: true
        Layout.topMargin: Theme.space4
        spacing: Theme.space1
        Eyebrow { text: qsTr("Step %1 of %2").arg(stepHead.number).arg(wizard.steps) }
        Text {
            textFormat: Text.PlainText
            Layout.fillWidth: true
            text: stepHead.title
            color: Theme.textPrimary
            font: Theme.typeDialogTitle
            wrapMode: Text.WordWrap
        }
    }

    // A label in the left column of a step's form.
    component FormLabel: Text {
        textFormat: Text.PlainText
        color: Theme.textPrimary
        font: Theme.typeLabelAsIs
        Layout.preferredWidth: 130
    }

    // A paragraph of a step.
    component StepText: Text {
        textFormat: Text.PlainText
        Layout.fillWidth: true
        wrapMode: Text.WordWrap
        color: Theme.textSecondary
        font: Theme.typeBody
        lineHeightMode: Text.FixedHeight
        lineHeight: Theme.lineBody
    }

    // As tall as the tallest step, so the buttons stay put from one to the
    // next; in a low window each step scrolls on its own height.
    onStepChanged: body.contentY = 0
    contentItem: GlassDialog.Body {
        id: body
        implicitHeight: Math.max(...Array.from(pages.children, (page) => page.implicitHeight))
        // Not a StackLayout: it left a wrapped line without its height.
        Item {
            id: pages
            Layout.fillWidth: true
            Layout.alignment: Qt.AlignTop
            implicitHeight: children[wizard.step].implicitHeight

            // ── 1. the console
            ColumnLayout {
                width: pages.width
                visible: wizard.step === 0
                spacing: Theme.space3
                StepHead {
                    number: 1
                    title: qsTr("First of all, where the console is.")
                }
                StepText {
                    text: qsTr("The IP is on the console under Settings → Network → View Connection "
                               + "Status. It has to be on the same network as this PC.")
                }
                Plate {
                    Layout.fillWidth: true
                    Layout.topMargin: Theme.space1
                    implicitHeight: formColumn.implicitHeight + 2 * Theme.cardPadding

                    ColumnLayout {
                        id: formColumn
                        x: Theme.cardPadding
                        y: Theme.cardPadding
                        width: parent.width - 2 * Theme.cardPadding
                        spacing: Theme.space3

                        GridLayout {
                            Layout.fillWidth: true
                            columns: 2
                            columnSpacing: Theme.space4
                            rowSpacing: Theme.space2
                            FormLabel { text: qsTr("IP address") }
                            StyledField {
                                id: addressInput
                                Layout.fillWidth: true
                                mono: true
                                placeholderText: "192.0.2.42"
                                onTextChanged: wizard.scheduleCheck()
                            }
                            FormLabel { text: qsTr("Name") }
                            StyledField {
                                id: consoleNameField
                                Layout.fillWidth: true
                                placeholderText: qsTr("Living room PS4")
                            }
                            // What a click on the console's card starts.
                            FormLabel { text: qsTr("Start with") }
                            StyledCombo {
                                id: startWizardBox
                                Layout.fillWidth: true
                                // Only once the check above found FTP answering.
                                enabled: wizard.probeFtpOk
                                model: [qsTr("Remote Play (with FTP and the installer)"), qsTr("FTP only")]
                                onEnabledChanged: if (!enabled) currentIndex = 0
                            }
                        }

                        // The answer of the automatic check, at the foot of the card.
                        EngravedRule { Layout.fillWidth: true }
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: Theme.space2
                            Rectangle {
                                id: probeDot
                                Layout.alignment: Qt.AlignVCenter
                                implicitWidth: Theme.space2
                                implicitHeight: Theme.space2
                                radius: Theme.corner(width)
                                color: wizard.probeColor
                                SequentialAnimation on opacity {
                                    running: wizard.probeState === "checking" && Theme.loops
                                    loops: Animation.Infinite
                                    onStopped: probeDot.opacity = 1
                                    NumberAnimation { to: Theme.pulseDimOpacity; duration: Theme.pulseBeat / 2 }
                                    NumberAnimation { to: 1; duration: Theme.pulseBeat / 2 }
                                }
                            }
                            Text {
                                textFormat: Text.PlainText
                                Layout.fillWidth: true
                                wrapMode: Text.WordWrap
                                text: wizard.probeText
                                color: wizard.probeInk
                                font: Theme.typeCaption
                            }
                        }
                    }
                }
            }

            // ── 2. what has to be enabled on the console
            ColumnLayout {
                width: pages.width
                visible: wizard.step === 1
                spacing: Theme.space3
                StepHead {
                    number: 2
                    title: qsTr("On the console:")
                }
                Plate {
                    Layout.fillWidth: true
                    Layout.topMargin: Theme.space1
                    implicitHeight: things.implicitHeight + 2 * Theme.cardPadding
                    NumberedSteps {
                        id: things
                        x: Theme.cardPadding
                        y: Theme.cardPadding
                        width: parent.width - 2 * Theme.cardPadding
                        spacing: Theme.space3
                        steps: [
                            qsTr("On a PS4: GoldHEN loaded, for its FTP server (port 2121), and Remote Package Installer "
                                 + "open, to install .pkg files from here."),
                            qsTr("On a PS5: a jailbreak with an FTP server and an installer: nexHEN, etaHEN with its "
                                 + "FTP and its installer turned on, or OnionHEN with its FTP plugin and Prospero Manager."),
                            qsTr("Remote Play enabled: Settings → Remote Play Connection Settings on a PS4, "
                                 + "Settings → System → Remote Play on a PS5.")
                        ]
                    }
                }
                RowLayout {
                    Layout.fillWidth: true
                    spacing: Theme.space2
                    Icon {
                        Layout.alignment: Qt.AlignTop
                        Layout.topMargin: Math.round((Theme.lineCaption - Theme.iconInline) / 2)
                        name: "info"
                        size: Theme.iconInline
                        color: Theme.textSecondary
                    }
                    Text {
                        textFormat: Text.PlainText
                        Layout.fillWidth: true
                        wrapMode: Text.WordWrap
                        color: Theme.textSecondary
                        font: Theme.typeCaption
                        lineHeightMode: Text.FixedHeight
                        lineHeight: Theme.lineCaption
                        text: qsTr("None of this is required right now — the indicators in the navigation "
                                   + "always say what is missing.")
                    }
                }
            }

            // ── 3. Remote Play
            ColumnLayout {
                width: pages.width
                visible: wizard.step === 2
                spacing: Theme.space3
                StepHead {
                    number: 3
                    title: qsTr("For Remote Play, the console has to authorise this PC.")
                }
                StepText {
                    text: qsTr("You need the PSN Account ID — the 64-bit number of the account that "
                               + "uses the console. Paste it however you have it: hexadecimal, decimal "
                               + "or base64. The conversion is done here. You can leave it blank and "
                               + "fill it in later.")
                }
                Plate {
                    Layout.fillWidth: true
                    Layout.topMargin: Theme.space1
                    implicitHeight: accountGrid.implicitHeight + 2 * Theme.cardPadding

                    GridLayout {
                        id: accountGrid
                        x: Theme.cardPadding
                        y: Theme.cardPadding
                        width: parent.width - 2 * Theme.cardPadding
                        columns: 2
                        columnSpacing: Theme.space4
                        rowSpacing: Theme.space2
                        FormLabel {
                            text: qsTr("Account ID (PSN)")
                            Layout.alignment: Qt.AlignTop
                            // On the field's text line.
                            Layout.topMargin: Math.round((Theme.controlHeight - Theme.lineBody) / 2)
                        }
                        AccountIdField {
                            id: accountWizardField
                            Layout.fillWidth: true
                            foldable: true
                        }
                    }
                }
            }
        }
    }
}
