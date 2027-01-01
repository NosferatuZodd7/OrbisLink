// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The console's own log (/dev/klog), live, in the log window: what the
// system, the kernel and the payloads write on the console, read from a klog
// server running there (klogsrv, GoldHEN or nexHEN on 3232, etaHEN on 9081). The
// lines come from `klog` (KlogController); this is only how they are shown.
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic
import QtQuick.Layouts

ColumnLayout {
    id: panel
    spacing: Theme.space3

    property bool followTail: true
    // The line the search last went to (for Enter, ↑ and ↓).
    property int currentMatch: -1

    function goToMatch(forward) {
        var from = currentMatch >= 0 ? currentMatch : (forward ? -1 : items.count)
        var row = klog.nextMatch(from, forward)
        if (row < 0)
            return
        currentMatch = row
        followTail = false
        items.positionViewAtIndex(row, ListView.Center)
    }

    function focusSearch() {
        searchField.forceActiveFocus()
        searchField.selectAll()
    }

    // A low window: icons without their words, so the tools take one line
    // and the log has the rest.
    readonly property bool low: Window.height > 0 && Window.height < 600

    readonly property string pausedText: klog.waitingLines > 0 ? qsTr("Paused, lines waiting: %1").arg(klog.waitingLines)
                                                               : qsTr("Paused")
    // In a low window the well has no room for the tag: the dialog's foot says it.
    readonly property string footNote: low && klog.paused ? pausedText : ""

    readonly property color stateColor: {
        if (klog.state === "connected") return Theme.ok
        if (klog.state === "connecting") return Theme.info
        if (klog.state === "waiting") return Theme.warn
        return Theme.textSecondary
    }

    Connections {
        target: klog
        function onAppended() {
            if (panel.followTail && !klog.paused)
                items.positionViewAtEnd()
        }
        function onSearchChanged() { panel.currentMatch = -1 }
    }

    // The connection: where the log comes from, how it is going, and the
    // button that starts or ends it, on one card.
    Plate {
        Layout.fillWidth: true
        implicitHeight: connectRow.implicitHeight + 2 * padding

        RowLayout {
            id: connectRow
            x: parent.padding
            width: parent.width - 2 * parent.padding
            anchors.verticalCenter: parent.verticalCenter
            spacing: Theme.space3

            // The dot sits on the status line, so it stays there whatever line follows.
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 0
                RowLayout {
                    Layout.fillWidth: true
                    spacing: Theme.space3
                    Rectangle {
                        id: stateDot
                        Layout.alignment: Qt.AlignVCenter
                        implicitWidth: Theme.space2
                        implicitHeight: Theme.space2
                        radius: Theme.corner(width)
                        color: panel.stateColor
                        SequentialAnimation on opacity {
                            running: klog.state === "connecting" && Theme.loops
                            loops: Animation.Infinite
                            alwaysRunToEnd: true
                            NumberAnimation { to: Theme.pulseDimOpacity; duration: Theme.slow }
                            NumberAnimation { to: 1; duration: Theme.slow }
                        }
                    }
                    ElideText {
                        Layout.fillWidth: true
                        text: klog.status
                        font: Theme.typeBodyStrong
                    }
                }
                Text {
                    textFormat: Text.PlainText
                    Layout.fillWidth: true
                    Layout.leftMargin: stateDot.implicitWidth + Theme.space3
                    visible: text.length > 0
                    text: klog.hint
                    color: Theme.textSecondary
                    font: Theme.typeCaption
                    wrapMode: Text.WordWrap
                }
                ElideText {
                    Layout.fillWidth: true
                    Layout.leftMargin: stateDot.implicitWidth + Theme.space3
                    visible: klog.hint.length === 0 && !klog.active
                    text: klog.address.length > 0
                          ? qsTr("Console in use: %1").arg(klog.address)
                          : qsTr("No console is in use.")
                    color: Theme.textSecondary
                    font: Theme.typeCaption
                }
            }
            Text {
                textFormat: Text.PlainText
                text: qsTr("Port")
                color: Theme.textSecondary
                font: Theme.typeBody
            }
            StyledField {
                id: portField
                Layout.preferredWidth: Theme.settingsNumberWidth
                text: klog.port
                mono: true
                horizontalAlignment: Text.AlignHCenter
                inputMethodHints: Qt.ImhDigitsOnly
                validator: IntValidator { bottom: 1; top: 65535 }
                Accessible.name: qsTr("Port")
                ToolTip.visible: portHover.hovered
                ToolTip.delay: Theme.tooltipDelay
                ToolTip.text: qsTr("klogsrv, GoldHEN and nexHEN: %1 · etaHEN: %2").arg(klog.defaultPort).arg(klog.etaHenPort)
                HoverHandler { id: portHover }
                onEditingFinished: {
                    if (acceptableInput)
                        klog.port = parseInt(text)
                    text = Qt.binding(function() { return klog.port })
                }
            }
            // The other usual port, in one click.
            StyledButton {
                text: klog.port === klog.etaHenPort ? String(klog.defaultPort) : String(klog.etaHenPort)
                ToolTip.visible: hovered
                ToolTip.delay: Theme.tooltipDelay
                ToolTip.text: klog.port === klog.etaHenPort ? qsTr("Use klogsrv's, GoldHEN's and nexHEN's port")
                                                            : qsTr("Use etaHEN's port")
                Accessible.name: ToolTip.text
                onClicked: klog.port = (klog.port === klog.etaHenPort ? klog.defaultPort : klog.etaHenPort)
            }
            StyledButton {
                primary: !klog.active
                iconName: klog.active ? "power" : "plug"
                // One width for both words: the row does not move when it changes.
                minimumWidth: Theme.settingsNumberWidth
                text: klog.active ? qsTr("Disconnect") : qsTr("Connect")
                enabled: klog.active || klog.address.length > 0
                onClicked: klog.active ? klog.stop() : klog.start()
            }
        }
    }

    // The tools over the lines: the search on the left, the flow on the right
    // (under the search when they do not fit beside it).
    Item {
        id: toolRow
        Layout.fillWidth: true
        readonly property real leftNeed: searchField.Layout.minimumWidth + searchTools.implicitWidth - searchField.implicitWidth
        readonly property bool stacked: width > 0 && leftNeed + Theme.space4 + flowTools.implicitWidth > width
        implicitHeight: searchTools.implicitHeight + (stacked ? Theme.space3 + flowTools.implicitHeight : 0)

        RowLayout {
            id: searchTools
            width: toolRow.stacked ? toolRow.width : toolRow.width - flowTools.implicitWidth - Theme.space4
            spacing: Theme.space2
            StyledField {
                id: searchField
                Layout.fillWidth: true
                Layout.minimumWidth: Theme.fieldNameWidth
                Layout.maximumWidth: Theme.listRowWidth
                search: true
                placeholderText: qsTr("search the console's log")
                text: klog.search
                onTextChanged: klog.search = text
                Keys.onReturnPressed: (event) => panel.goToMatch(!(event.modifiers & Qt.ShiftModifier))
                Keys.onEnterPressed: (event) => panel.goToMatch(!(event.modifiers & Qt.ShiftModifier))
                Keys.onUpPressed: panel.goToMatch(false)
                Keys.onDownPressed: panel.goToMatch(true)
            }
            StyledButton {
                iconName: "arrow-up"
                enabled: klog.matchCount > 0
                Accessible.name: qsTr("Previous match")
                ToolTip.visible: hovered
                ToolTip.delay: Theme.tooltipDelay
                ToolTip.text: qsTr("Previous match")
                onClicked: panel.goToMatch(false)
            }
            StyledButton {
                iconName: "arrow-down"
                enabled: klog.matchCount > 0
                Accessible.name: qsTr("Next match")
                ToolTip.visible: hovered
                ToolTip.delay: Theme.tooltipDelay
                ToolTip.text: qsTr("Next match")
                onClicked: panel.goToMatch(true)
            }
            Text {
                textFormat: Text.PlainText
                visible: klog.search.length > 0
                text: qsTr("Matches: %1").arg(klog.matchCount)
                color: klog.matchCount > 0 ? Theme.textSecondary : Theme.warnText
                font: Theme.typeCaption
            }
            StyledButton {
                iconName: "filter"
                text: panel.low ? "" : qsTr("Only matching lines")
                Accessible.name: qsTr("Only matching lines")
                ToolTip.visible: panel.low && hovered
                ToolTip.delay: Theme.tooltipDelay
                ToolTip.text: qsTr("Only matching lines")
                chosen: klog.filterOnly
                enabled: klog.search.length > 0 || klog.filterOnly
                Accessible.checkable: true
                Accessible.checked: klog.filterOnly
                onClicked: klog.filterOnly = !klog.filterOnly
            }
            Item { Layout.fillWidth: true }
        }
        RowLayout {
            id: flowTools
            x: toolRow.stacked ? 0 : toolRow.width - width
            y: toolRow.stacked ? searchTools.implicitHeight + Theme.space3
                               : Math.round((searchTools.implicitHeight - implicitHeight) / 2)
            spacing: Theme.space2
            StyledButton {
                iconName: klog.paused ? "play" : "pause"
                chosen: klog.paused
                readonly property string label: klog.paused
                      ? (klog.waitingLines > 0 ? qsTr("Resume (%1 waiting)").arg(klog.waitingLines) : qsTr("Resume"))
                      : qsTr("Pause")
                text: panel.low ? "" : label
                Accessible.name: label
                ToolTip.visible: panel.low && hovered
                ToolTip.delay: Theme.tooltipDelay
                ToolTip.text: label
                onClicked: klog.paused = !klog.paused
            }
            StyledButton {
                iconName: "trash"
                text: panel.low ? "" : qsTr("Clear")
                Accessible.name: qsTr("Clear")
                ToolTip.visible: panel.low && hovered
                ToolTip.delay: Theme.tooltipDelay
                ToolTip.text: qsTr("Clear")
                enabled: klog.lineCount > 0 || klog.waitingLines > 0
                onClicked: {
                    panel.currentMatch = -1
                    klog.clear()
                }
            }
            Rectangle {
                Layout.leftMargin: Theme.space1
                Layout.rightMargin: Theme.space1
                Layout.preferredWidth: Theme.hairline
                Layout.preferredHeight: Theme.space5
                color: Theme.divider
            }
            StyledCheck {
                Layout.fillWidth: false
                text: qsTr("Auto-scroll")
                checked: panel.followTail
                onToggled: {
                    panel.followTail = checked
                    checked = Qt.binding(function() { return panel.followTail })
                    if (panel.followTail)
                        items.positionViewAtEnd()
                }
            }
        }
    }

    // The lines, in a well one step below the sheet, in the mono. A click
    // selects a line, Shift+click a run of them.
    Plate {
        Layout.fillWidth: true
        Layout.fillHeight: true
        level: "sunken"

        ListView {
            id: items
            anchors.fill: parent
            anchors.margins: Theme.space3
            anchors.rightMargin: Theme.space1
            // Clear of the tag that says it is paused.
            anchors.bottomMargin: Theme.space3 + (pausedTag.visible ? pausedTag.height + Theme.space2 : 0)
            clip: true
            model: klog.lines
            boundsBehavior: Flickable.StopAtBounds
            reuseItems: true
            ScrollBar.vertical: ThemedScrollBar { }

            // Scrolling up by hand stops following the tail; back at the
            // bottom, it follows again.
            onMovementEnded: panel.followTail = atYEnd

            delegate: Rectangle {
                id: row
                required property int index
                required property string text
                required property bool match
                required property bool selected
                width: items.width - Theme.space3
                implicitHeight: line.implicitHeight
                radius: Theme.radiusRow / 2
                // Picked lines on the selection fill; lines holding the search
                // on the warning's, the one gone to twice over.
                color: row.selected ? Theme.selectionFill
                     : row.index === panel.currentMatch ? Theme.over(Theme.warnFill, Theme.warnFill)
                     : row.match ? Theme.warnFill
                     : "transparent"
                Text {
                    id: line
                    textFormat: Text.PlainText
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.leftMargin: Theme.space1
                    anchors.rightMargin: Theme.space1
                    text: row.text.length > 0 ? row.text : " "
                    color: row.selected ? Theme.selectionText : Theme.textPrimary
                    font: Theme.typeMonoSmall
                    wrapMode: Text.WrapAnywhere
                }
                MouseArea {
                    anchors.fill: parent
                    onClicked: (mouse) => {
                        items.forceActiveFocus()
                        klog.select(row.index, mouse.modifiers & Qt.ShiftModifier)
                    }
                }
            }

            Keys.onEscapePressed: (event) => {
                if (klog.hasSelection) {
                    klog.selectNone()
                    event.accepted = true
                } else {
                    event.accepted = false
                }
            }
        }

        // Empty: what to do, in the well's place.
        StateView {
            anchors.centerIn: parent
            width: Math.min(parent.width - 2 * Theme.space6, Theme.stateViewWidth)
            visible: items.count === 0
            kind: "empty"
            iconName: "terminal"
            brief: parent.height < Theme.listRowWidth / 2
            text: klog.filterOnly && klog.lineCount > 0
                  ? qsTr("No line holds \"%1\".").arg(klog.search)
                  : klog.state === "connected"
                    ? qsTr("Connected. Waiting for the console to write something.")
                    : klog.klogsrvTooOld
                    ? qsTr("Connect to see the console's kernel log as it is written. A klog server must be running on the console: on this PS5's firmware, nexHEN's (the klogsrv 0.9 payload stops at 13.60).")
                    : qsTr("Connect to see the console's kernel log as it is written. A klog server must be running on the console (klogsrv, GoldHEN's, nexHEN's or etaHEN's).")
        }

        // Paused with lines waiting: said on a tag at the foot of the well.
        Tag {
            id: pausedTag
            anchors.horizontalCenter: parent.horizontalCenter
            anchors.bottom: parent.bottom
            anchors.bottomMargin: Theme.space3
            visible: klog.paused && !panel.low
            tone: "warn"
            solid: true
            maximumWidth: parent.width - 2 * Theme.space3
            text: panel.pausedText
        }
    }

    Shortcut {
        sequences: [StandardKey.Copy]
        enabled: panel.visible && klog.hasSelection && !searchField.activeFocus && !portField.activeFocus
        onActivated: klog.copySelection()
    }
    Shortcut {
        sequences: [StandardKey.Find]
        enabled: panel.visible
        onActivated: panel.focusSearch()
    }
}
