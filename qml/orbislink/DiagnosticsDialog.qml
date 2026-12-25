// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The log window. It serves two purposes: watching live what the
// application is doing (above all Remote Play, which has many steps and
// can fail at any of them), and producing a file that can be attached
// to a message without having to explain anything.
//
// On the dialog shell: the two logs as tabs; over each, its tools on one
// line (a search field and filters on the left, how the log runs on the
// right; the right part goes under the left one when they do not fit);
// the lines in a sunken well in the mono, the file's path under them; the
// ways to take the log away in the footer.
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic
import QtQuick.Layouts
import QtQuick.Dialogs

GlassDialog {
    id: dialog
    size: "xl"
    title: qsTr("Log and diagnostics")
    height: Math.min(Theme.dialogMaxHeight, parent ? parent.height - 2 * Theme.space6 : Theme.dialogMaxHeight)

    property bool followTail: true
    // 0: this application's log; 1: the console's own (klog).
    property int tab: 0
    // What the last export of the console's log did, for a few seconds.
    property string klogNote: ""
    property bool klogNoteError: false
    // The words searched for, and which lines by their level: "", "WARNING" or "ERROR".
    property string filter: ""
    property string level: ""
    // How many warnings and errors the lines hold, for the filters' counts.
    property int warnCount: 0
    property int errorCount: 0

    function isError(level) { return level === "ERRO" || level === "ERROR" }
    function isWarning(level) { return level === "AVISO" || level === "WARNING" }

    function levelColor(level) {
        if (isError(level)) return Theme.errorText
        if (isWarning(level)) return Theme.warnText
        if (level === "DEBUG") return Theme.textSecondary
        return Theme.textPrimary
    }

    // The list shows "shown": the lines that match the filters, each with the
    // serial of its line in "lines" (hiding delegates instead relaid the
    // whole list out on every keystroke).
    property int serial: 0
    function matches(message, lineLevel) {
        if (level === "ERROR" && !isError(lineLevel)) return false
        if (level === "WARNING" && !isWarning(lineLevel)) return false
        return filter.length === 0 || message.toLowerCase().indexOf(filter.toLowerCase()) >= 0
    }
    function refilter() {
        shown.clear()
        for (var i = 0; i < lines.count; ++i) {
            var line = lines.get(i)
            if (matches(line.message, line.level))
                shown.append({ "message": line.message, "level": line.level, "n": line.n })
        }
    }
    onFilterChanged: refilter()
    onLevelChanged: refilter()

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
        var lineLevel = ""
        var openAt = line.indexOf("[")
        var closeAt = line.indexOf("]")
        if (openAt > 0 && closeAt > openAt)
            lineLevel = line.substring(openAt + 1, closeAt)
        var n = serial++
        lines.append({ "message": line, "level": lineLevel, "n": n })
        if (matches(line, lineLevel))
            shown.append({ "message": line, "level": lineLevel, "n": n })
        if (isError(lineLevel)) errorCount++
        else if (isWarning(lineLevel)) warnCount++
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

    footer: GlassDialog.Footer {
        // The console's log: what is kept, or what the last export did.
        leading: Text {
            visible: dialog.tab === 1
            Layout.fillWidth: true
            text: dialog.klogNote.length > 0 ? dialog.klogNote : klogPanel.footNote.length > 0 ? klogPanel.footNote : (klog.droppedLines > 0
                   ? qsTr("%1 lines kept (the newest %2); %3 older ones dropped")
                         .arg(klog.lineCount).arg(klog.maxLines).arg(klog.droppedLines)
                   : qsTr("%1 lines kept (the newest %2)").arg(klog.lineCount).arg(klog.maxLines))
                  + (klog.hasSelection ? "  ·  " + qsTr("Ctrl+C copies the selected lines") : "")
            textFormat: Text.PlainText
            color: dialog.klogNoteError ? Theme.errorText : Theme.textSecondary
            font: Theme.typeCaption
            wrapMode: Text.WordWrap
        }
        // Opt-in: addresses, MAC addresses, ids and names taken out.
        StyledButton {
            visible: dialog.tab === 0
            text: qsTr("Save a report to share")
            iconName: "shield-check"
            ToolTip.visible: hovered
            ToolTip.delay: Theme.tooltipDelay
            ToolTip.text: qsTr("Saves the report to the desktop with addresses, MAC addresses, ids and names "
                               + "taken out. Read it before you send it.")
            onClicked: {
                var path = app.exportSharedReport("")
                if (path.length > 0)
                    app.openLocalFolder(path)
            }
        }
        StyledButton {
            visible: dialog.tab === 0
            text: qsTr("Save to…")
            iconName: "folder"
            onClicked: diagnosticsDestination.open()
        }
        StyledButton {
            visible: dialog.tab === 0
            text: qsTr("Save to the desktop")
            iconName: "save"
            primary: true
            onClicked: {
                var path = app.exportDiagnostics("")
                if (path.length > 0)
                    app.openLocalFolder(path)
            }
        }
        StyledButton {
            visible: dialog.tab === 1
            text: qsTr("Copy selected")
            iconName: "copy"
            enabled: klog.hasSelection
            onClicked: klog.copySelection()
        }
        StyledButton {
            visible: dialog.tab === 1
            text: qsTr("Copy all")
            iconName: "copy"
            enabled: klog.lineCount > 0 || klog.waitingLines > 0
            onClicked: klog.copyAll()
        }
        StyledButton {
            visible: dialog.tab === 1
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

    contentItem: ColumnLayout {
        spacing: Theme.space3

        // Which log: this application's, or the console's own. The hairline
        // runs the body's width.
        Item {
            Layout.fillWidth: true
            implicitHeight: logTabs.implicitHeight
            ShelfTile.TabTrack {
                width: parent.width
                height: logTabs.height
            }
            TabBar {
                id: logTabs
                width: Math.min(implicitWidth, parent.width)
                currentIndex: dialog.tab
                onCurrentIndexChanged: dialog.tab = currentIndex
                spacing: 0
                background: null
                StyledTab {
                    // As wide as its name: the two names differ in length.
                    width: implicitWidth
                    text: qsTr("Application log")
                }
                StyledTab {
                    width: implicitWidth
                    text: klog.active ? qsTr("Console log (klog) ●") : qsTr("Console log (klog)")
                }
            }
        }

        PageStack {
            Layout.fillWidth: true
            Layout.fillHeight: true
            currentIndex: dialog.tab

            ColumnLayout {
                spacing: Theme.space3

                // What to show on the left, how the log runs on the right.
                Item {
                    id: toolRow
                    Layout.fillWidth: true
                    readonly property real leftNeed: filterField.Layout.minimumWidth + Theme.space2 + levels.implicitWidth
                    readonly property bool stacked: width > 0 && leftNeed + Theme.space4 + runTools.implicitWidth > width
                    implicitHeight: leftTools.implicitHeight + (stacked ? Theme.space3 + runTools.implicitHeight : 0)

                    RowLayout {
                        id: leftTools
                        width: toolRow.stacked ? toolRow.width : toolRow.width - runTools.implicitWidth - Theme.space4
                        spacing: Theme.space2
                        StyledField {
                            id: filterField
                            Layout.fillWidth: true
                            Layout.minimumWidth: Theme.fieldNameWidth
                            Layout.maximumWidth: Theme.listRowWidth
                            search: true
                            placeholderText: qsTr("Filter the lines")
                            text: dialog.filter
                            onTextChanged: dialog.filter = text
                        }
                        // Every line, or only the warnings or the errors, with how many there are.
                        SegmentedControl {
                            id: levels
                            model: [qsTr("All (%1)").arg(lines.count), qsTr("Warnings (%1)").arg(dialog.warnCount),
                                    qsTr("Errors (%1)").arg(dialog.errorCount)]
                            currentIndex: dialog.level === "WARNING" ? 1 : dialog.level === "ERROR" ? 2 : 0
                            onActivated: (index) => dialog.level = ["", "WARNING", "ERROR"][index]
                        }
                        Item { Layout.fillWidth: true }
                    }
                    RowLayout {
                        id: runTools
                        x: toolRow.stacked ? 0 : toolRow.width - width
                        y: toolRow.stacked ? leftTools.implicitHeight + Theme.space3
                                           : Math.round((leftTools.implicitHeight - implicitHeight) / 2)
                        spacing: Theme.space3
                        StyledCheck {
                            Layout.fillWidth: false
                            text: qsTr("Remote Play detail")
                            checked: app.streamVerbose()
                            onCheckedChanged: app.setStreamVerbose(checked)
                        }
                        Rectangle {
                            Layout.preferredWidth: Theme.hairline
                            Layout.preferredHeight: Theme.space5
                            color: Theme.divider
                        }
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
                    level: "sunken"

                    ListView {
                        id: items
                        anchors.fill: parent
                        anchors.margins: Theme.space3
                        anchors.rightMargin: Theme.space1
                        clip: true
                        model: shown
                        boundsBehavior: Flickable.StopAtBounds
                        ScrollBar.vertical: ScrollBar { }

                        delegate: Text {
                            width: items.width - Theme.space3
                            text: model.message
                            textFormat: Text.PlainText
                            color: dialog.levelColor(model.level)
                            font: Theme.typeMonoSmall
                            wrapMode: Text.WrapAnywhere
                        }
                    }

                    StateView {
                        anchors.centerIn: parent
                        width: Math.min(parent.width - 2 * Theme.space6, Theme.stateViewWidth)
                        visible: lines.count === 0
                        kind: "empty"
                        iconName: "file"
                        brief: parent.height < Theme.listRowWidth / 2
                        text: qsTr("Nothing logged yet.")
                    }
                }
                // Where the log's file is, under it, and a copy of everything
                // (here, not in the footer: four buttons there stack in
                // pt-PT and leave a low window's log no height).
                RowLayout {
                    Layout.fillWidth: true
                    spacing: Theme.space2
                    Icon {
                        name: "file"
                        size: Theme.iconInline
                        color: Theme.textSecondary
                    }
                    ElideText {
                        Layout.fillWidth: true
                        text: app.logFilePath()
                        textFormat: Text.PlainText
                        color: Theme.textSecondary
                        font: Theme.typeMonoSmall
                        elide: Text.ElideMiddle
                    }
                    StyledButton {
                        subtle: true
                        chip: true
                        text: qsTr("Copy everything")
                        iconName: "copy"
                        onClicked: app.copyDiagnosticsToClipboard()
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
