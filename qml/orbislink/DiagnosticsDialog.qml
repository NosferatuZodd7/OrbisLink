// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The log window. It serves two purposes: watching live what the
// application is doing (above all Remote Play, which has many steps and
// can fail at any of them), and producing a file that can be attached
// to a message without having to explain anything.
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic
import QtQuick.Layouts
import QtQuick.Dialogs

Dialog {
    id: dialog
    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(parent ? parent.width - 60 : 900, 900)
    height: Math.min(parent ? parent.height - 60 : 620, 620)
    modal: true
    padding: 0

    property bool followTail: true
    // 0: this application's log; 1: the console's own (klog).
    property int tab: 0
    // What the last export of the console's log did, for a few seconds.
    property string klogNote: ""
    property bool klogNoteError: false
    property string filter: ""
    // How many warnings and errors the lines on screen hold, for the strip
    // of figures at the top.
    property int warnCount: 0
    property int errorCount: 0

    function isError(level) { return level === "ERRO" || level === "ERROR" }
    function isWarning(level) { return level === "AVISO" || level === "WARNING" }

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

    // On paper the state colours are too light to read as text: a shade darker.
    function levelColor(level) {
        if (level === "ERRO" || level === "ERROR")
            return Theme.light ? Qt.darker(Theme.error, 1.3) : Theme.error
        if (level === "AVISO" || level === "WARNING")
            return Theme.light ? Qt.darker(Theme.warn, 1.35) : Theme.warn
        if (level === "DEBUG") return Theme.textSecondary
        return Theme.text
    }

    // The list shows "shown": the lines that match the filter, each with the
    // serial of its line in "lines" (hiding delegates instead relaid the
    // whole list out on every keystroke).
    property int serial: 0
    function matches(message) {
        return filter.length === 0 || message.toLowerCase().indexOf(filter.toLowerCase()) >= 0
    }
    function refilter() {
        shown.clear()
        for (var i = 0; i < lines.count; ++i) {
            var line = lines.get(i)
            if (matches(line.message))
                shown.append({ "message": line.message, "level": line.level, "n": line.n })
        }
    }
    onFilterChanged: refilter()

    function load() {
        lines.clear()
        shown.clear()
        warnCount = 0
        errorCount = 0
        var recent = app.recentLog(1000)
        for (var i = 0; i < recent.length; ++i)
            append(recent[i])
        if (followTail)
            items.positionViewAtEnd()
    }

    // Lines coming from the log already carry "date [level] text".
    function append(line) {
        var level = ""
        var openAt = line.indexOf("[")
        var closeAt = line.indexOf("]")
        if (openAt > 0 && closeAt > openAt)
            level = line.substring(openAt + 1, closeAt)
        var n = serial++
        lines.append({ "message": line, "level": level, "n": n })
        if (matches(line))
            shown.append({ "message": line, "level": level, "n": n })
        if (isError(level)) errorCount++
        else if (isWarning(level)) warnCount++
        while (lines.count > 2000) {
            var gone = lines.get(0)
            if (isError(gone.level)) errorCount--
            else if (isWarning(gone.level)) warnCount--
            if (shown.count > 0 && shown.get(0).n === gone.n)
                shown.remove(0)
            lines.remove(0)
        }
    }

    onOpened: load()

    ListModel { id: lines }
    ListModel { id: shown }

    Connections {
        target: app
        function onLogLine(level, text) {
            if (!dialog.visible)
                return
            // Rebuilds the line as it appears in the file.
            dialog.append(Qt.formatDateTime(new Date(), "yyyy-MM-dd hh:mm:ss.zzz")
                               + " [" + level + "] " + text)
            if (dialog.followTail)
                items.positionViewAtEnd()
        }
    }

    header: DialogHeader {
        eyebrow: qsTr("Diagnostics")
        title: qsTr("Log and diagnostics")
        dialog: dialog
    }

    footer: Item {
        implicitHeight: dialog.tab === 0 ? Math.max(Theme.dialogFooter, appFooter.implicitHeight + 2 * Theme.dialogInner)
                                         : Theme.dialogFooter
        // The log's path beside the buttons; on a line of its own above them
        // when they leave it no room (pt-PT, 150 %). The buttons wrap onto a
        // second line when even a line of their own is too narrow.
        Item {
            id: appFooter
            readonly property bool stacked: appButtons.rowWidth + 200 > width
            visible: dialog.tab === 0
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            anchors.leftMargin: Theme.dialogMargin
            anchors.rightMargin: Theme.dialogMargin
            implicitHeight: stacked ? appPath.implicitHeight + Theme.space2 + appButtons.height
                                    : appButtons.height
            RowLayout {
                id: appPath
                anchors.left: parent.left
                anchors.right: appFooter.stacked ? parent.right : appButtons.left
                anchors.rightMargin: appFooter.stacked ? 0 : Theme.space2
                y: appFooter.stacked ? 0 : Math.round((appButtons.height - height) / 2)
                spacing: Theme.space2
                Icon {
                    name: "file"
                    size: Theme.iconInline
                    color: Theme.textSecondary
                }
                Text {
                    Layout.fillWidth: true
                    text: app.logFilePath()
                    color: Theme.textSecondary
                    font.family: Theme.fontMono
                    font.pixelSize: Theme.fontCaption
                    elide: Text.ElideMiddle
                    ToolTip.visible: pathHover.hovered && truncated
                    ToolTip.text: text
                    HoverHandler { id: pathHover }
                }
            }
            Flow {
                id: appButtons
                readonly property real rowWidth: copyButton.implicitWidth + reportButton.implicitWidth
                                                 + saveToButton.implicitWidth + desktopButton.implicitWidth + 3 * spacing
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                width: Math.min(parent.width, rowWidth)
                spacing: Theme.space2
                StyledButton {
                    id: copyButton
                    text: qsTr("Copy everything")
                    iconName: "copy"
                    onClicked: app.copyDiagnosticsToClipboard()
                }
                // Opt-in: addresses, MAC addresses, ids and names taken out.
                StyledButton {
                    id: reportButton
                    text: qsTr("Save a report to share")
                    iconName: "shield-check"
                    ToolTip.visible: hovered
                    ToolTip.delay: 400
                    ToolTip.text: qsTr("Saves the report to the desktop with addresses, MAC addresses, ids and names "
                                       + "taken out. Read it before you send it.")
                    onClicked: {
                        var path = app.exportSharedReport("")
                        if (path.length > 0)
                            app.openLocalFolder(path)
                    }
                }
                StyledButton {
                    id: saveToButton
                    text: qsTr("Save to…")
                    iconName: "folder"
                    onClicked: diagnosticsDestination.open()
                }
                StyledButton {
                    id: desktopButton
                    text: qsTr("Save to the desktop")
                    iconName: "save"
                    primary: true
                    onClicked: {
                        var path = app.exportDiagnostics("")
                        if (path.length > 0)
                            app.openLocalFolder(path)
                    }
                }
            }
        }
        // The console's log: what is kept, and ways to take it away.
        RowLayout {
            visible: dialog.tab === 1
            anchors.fill: parent
            anchors.margins: Theme.dialogInner
            anchors.leftMargin: Theme.dialogMargin
            anchors.rightMargin: Theme.dialogMargin
            spacing: 8
            Icon {
                name: "terminal"
                size: 14
                color: Theme.textSecondary
            }
            Text {
                Layout.fillWidth: true
                text: dialog.klogNote.length > 0 ? dialog.klogNote : (klog.droppedLines > 0
                       ? qsTr("%1 lines kept (the newest %2); %3 older ones dropped")
                             .arg(klog.lineCount).arg(klog.maxLines).arg(klog.droppedLines)
                       : qsTr("%1 lines kept (the newest %2)").arg(klog.lineCount).arg(klog.maxLines))
                      + (klog.hasSelection ? "  ·  " + qsTr("Ctrl+C copies the selected lines") : "")
                color: dialog.klogNoteError ? (Theme.light ? Qt.darker(Theme.error, 1.3) : Theme.error) : Theme.textSecondary
                font.pixelSize: Theme.fontCaption
                elide: Text.ElideMiddle
            }
            StyledButton {
                text: qsTr("Copy selected")
                iconName: "copy"
                enabled: klog.hasSelection
                onClicked: klog.copySelection()
            }
            StyledButton {
                text: qsTr("Copy all")
                iconName: "copy"
                enabled: klog.lineCount > 0 || klog.waitingLines > 0
                onClicked: klog.copyAll()
            }
            StyledButton {
                text: qsTr("Export…")
                iconName: "save"
                primary: true
                enabled: klog.lineCount > 0 || klog.waitingLines > 0
                onClicked: {
                    klogExport.currentFile = klog.suggestedFile()
                    klogExport.open()
                }
            }
        }
    }

    // A figure of the log on a quiet pane of glass, as the dashboard shows
    // its own: the number large, what it counts in small capitals. A click
    // shows only those lines (a second click shows everything again).
    component StatTile: Plate {
        id: tile
        property string label: ""
        property int value: 0
        property color tone: Theme.ink
        property string filterKey: ""
        readonly property bool chosen: filterKey.length > 0 && dialog.filter === filterKey
        Layout.fillWidth: true
        Layout.preferredHeight: 64
        hoverable: filterKey.length > 0
        color: chosen ? (Theme.light ? Qt.rgba(1, 1, 1, 0.92) : Qt.rgba(1, 1, 1, 0.14))
                      : Theme.light ? Qt.rgba(1, 1, 1, 0.45) : Qt.rgba(1, 1, 1, hovered ? 0.07 : 0.045)
        Accessible.role: filterKey.length > 0 ? Accessible.Button : Accessible.StaticText
        Accessible.name: label + ": " + value
        ColumnLayout {
            anchors.left: parent.left
            anchors.leftMargin: 18
            anchors.verticalCenter: parent.verticalCenter
            spacing: 2
            Eyebrow { text: tile.label; color: Theme.textSecondary }
            Text {
                text: tile.value
                color: tile.value > 0 ? (Theme.light ? Qt.darker(tile.tone, 1.3) : tile.tone) : Theme.ink
                font.family: Theme.fontMono
                font.pixelSize: Theme.fontHeading
                font.weight: Font.DemiBold
            }
        }
        MouseArea {
            anchors.fill: parent
            enabled: tile.filterKey.length > 0
            cursorShape: Qt.PointingHandCursor
            onClicked: dialog.filter = tile.chosen ? "" : tile.filterKey
        }
    }

    contentItem: ColumnLayout {
        spacing: 12

        // Which log: this application's, or the console's own.
        TabBar {
            Layout.fillWidth: false
            Layout.leftMargin: Theme.dialogMargin
            Layout.rightMargin: Theme.dialogMargin
            currentIndex: dialog.tab
            onCurrentIndexChanged: dialog.tab = currentIndex
            spacing: 0
            background: ShelfTile.TabTrack {}
            StyledTab {
                // As wide as its name: the two names differ in length.
                width: implicitWidth
                text: qsTr("Application log")
            }
            StyledTab {
                // As wide as its name: the two names differ in length.
                width: implicitWidth
                text: klog.active ? qsTr("Console log (klog) ●") : qsTr("Console log (klog)")
            }
        }

        StackLayout {
        Layout.fillWidth: true
        Layout.fillHeight: true
        currentIndex: dialog.tab

        ColumnLayout {
        spacing: 12

        // The figures: lines, warnings, errors; and how the log runs.
        RowLayout {
            Layout.fillWidth: true
            Layout.leftMargin: Theme.dialogMargin
            Layout.rightMargin: Theme.dialogMargin
            Layout.topMargin: 4
            spacing: 10
            StatTile { label: qsTr("Lines"); value: lines.count }
            StatTile { label: qsTr("Warnings"); value: dialog.warnCount; tone: Theme.warn; filterKey: "WARNING" }
            StatTile { label: qsTr("Errors"); value: dialog.errorCount; tone: Theme.error; filterKey: "ERROR" }
        }

        // The tools over the log, on a glass bar: what to show on the left,
        // how the log runs on the right.
        Plate {
            Layout.fillWidth: true
            Layout.leftMargin: Theme.dialogMargin
            Layout.rightMargin: Theme.dialogMargin
            Layout.preferredHeight: toolRow.implicitHeight + 12
            radius: height / 2
            color: Theme.light ? Qt.rgba(1, 1, 1, 0.45) : Qt.rgba(1, 1, 1, 0.045)

            RowLayout {
                id: toolRow
                anchors.fill: parent
                anchors.leftMargin: 6
                anchors.rightMargin: 16
                spacing: 8
                StyledField {
                    id: filterField
                    Layout.fillWidth: true
                    Layout.maximumWidth: 360
                    leftPadding: 38
                    placeholderText: qsTr("Filter the lines")
                    text: dialog.filter
                    onTextChanged: dialog.filter = text
                    Icon {
                        anchors.left: parent.left
                        anchors.leftMargin: 14
                        anchors.verticalCenter: parent.verticalCenter
                        name: "search"
                        size: 15
                        color: Theme.textSecondary
                    }
                }
                StyledButton {
                    chip: true
                    iconName: "alert"
                    text: qsTr("Errors only")
                    primary: dialog.filter === "ERROR"
                    onClicked: dialog.filter = dialog.filter === "ERROR" ? "" : "ERROR"
                }
                StyledButton {
                    chip: true
                    text: qsTr("Clear filter")
                    enabled: dialog.filter.length > 0
                    onClicked: dialog.filter = ""
                }
                Item { Layout.fillWidth: true }
                StyledCheck {
                    Layout.fillWidth: false
                    text: qsTr("Remote Play detail")
                    checked: app.streamVerbose()
                    onCheckedChanged: app.setStreamVerbose(checked)
                }
                Rectangle { Layout.preferredWidth: 1; Layout.preferredHeight: 20; color: Theme.glassEdge }
                StyledCheck {
                    Layout.fillWidth: false
                    text: qsTr("Follow the tail")
                    checked: dialog.followTail
                    onCheckedChanged: dialog.followTail = checked
                }
            }
        }

        // The log itself, in a well one step below the sheet, in the mono.
        Plate {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.leftMargin: Theme.dialogMargin
            Layout.rightMargin: Theme.dialogMargin
            Layout.bottomMargin: 4
            sunken: true
            radius: Theme.radius

            ListView {
                id: items
                anchors.fill: parent
                anchors.margins: 16
                anchors.rightMargin: 6
                clip: true
                model: shown
                spacing: 2
                ScrollBar.vertical: ScrollBar { }

                delegate: Text {
                    width: items.width - 10
                    text: model.message
                    color: dialog.levelColor(model.level)
                    font.family: Theme.fontMono
                    font.pixelSize: Theme.fontCaption
                    lineHeight: 1.1
                    wrapMode: Text.WrapAnywhere
                }
            }

            // Empty: a faint icon and one line.
            Column {
                anchors.centerIn: parent
                visible: lines.count === 0
                spacing: 10
                Icon {
                    anchors.horizontalCenter: parent.horizontalCenter
                    name: "file"
                    size: 22
                    color: Theme.alpha(Theme.textSecondary, 0.6)
                }
                Text {
                    anchors.horizontalCenter: parent.horizontalCenter
                    text: qsTr("Nothing logged yet.")
                    color: Theme.textSecondary
                    font.pixelSize: Theme.fontSmall
                }
            }
        }
        }

        // The console's kernel log, live.
        KlogPanel {
            id: klogPanel
        }
        }
    }

    FileDialog {
        id: klogExport
        title: qsTr("Export the console's log")
        fileMode: FileDialog.SaveFile
        defaultSuffix: "txt"
        nameFilters: [qsTr("Text files (*.txt)"), qsTr("All files (*)")]
        onAccepted: {
            var error = klog.exportTo(selectedFile)
            dialog.klogNoteError = error.length > 0
            dialog.klogNote = error.length > 0 ? error : qsTr("Saved to %1").arg(klog.localPath(selectedFile))
            klogNoteTimer.restart()
        }
    }
    Timer {
        id: klogNoteTimer
        interval: 8000
        onTriggered: dialog.klogNote = ""
    }

    FolderDialog {
        id: diagnosticsDestination
        title: qsTr("Where to save the diagnostics")
        onAccepted: {
            var path = app.exportDiagnostics(selectedFolder)
            if (path.length > 0)
                app.openLocalFolder(path)
        }
    }
}
