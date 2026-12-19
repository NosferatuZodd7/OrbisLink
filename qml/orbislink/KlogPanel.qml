// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The console's own log (/dev/klog), live, in the log window: what the
// system, the kernel and the payloads write on the console, read from a klog
// server running there (klogsrv or GoldHEN on 3232, etaHEN on 9081). The
// lines come from `klog` (KlogController); this is only how they are shown.
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic
import QtQuick.Layouts

ColumnLayout {
    id: panel
    spacing: 12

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

    readonly property color stateColor: {
        if (klog.state === "connected") return Theme.ok
        if (klog.state === "connecting") return Theme.accent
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
    // button that starts or ends it.
    Plate {
        Layout.fillWidth: true
        Layout.leftMargin: Theme.dialogMargin
        Layout.rightMargin: Theme.dialogMargin
        Layout.topMargin: 4
        Layout.preferredHeight: connectRow.implicitHeight + 24
        radius: Theme.radius
        color: Theme.light ? Qt.rgba(1, 1, 1, 0.45) : Qt.rgba(1, 1, 1, 0.045)

        RowLayout {
            id: connectRow
            anchors.fill: parent
            anchors.leftMargin: 18
            anchors.rightMargin: 12
            spacing: 12

            Rectangle {
                Layout.alignment: Qt.AlignVCenter
                width: 9
                height: 9
                radius: 4.5
                color: panel.stateColor
                SequentialAnimation on opacity {
                    running: klog.state === "connecting"
                    loops: Animation.Infinite
                    alwaysRunToEnd: true
                    NumberAnimation { to: 0.3; duration: 500 }
                    NumberAnimation { to: 1; duration: 500 }
                }
            }
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 3
                Text {
                    Layout.fillWidth: true
                    text: klog.status
                    color: Theme.text
                    font.pixelSize: Theme.fontSmall
                    font.weight: Font.Medium
                    elide: Text.ElideRight
                }
                Text {
                    Layout.fillWidth: true
                    visible: text.length > 0
                    text: klog.hint
                    color: Theme.textSecondary
                    font.pixelSize: Theme.fontCaption
                    wrapMode: Text.WordWrap
                }
                Text {
                    Layout.fillWidth: true
                    visible: klog.hint.length === 0 && !klog.active
                    text: klog.address.length > 0
                          ? qsTr("Console in use: %1").arg(klog.address)
                          : qsTr("No console is in use.")
                    color: Theme.textSecondary
                    font.pixelSize: Theme.fontCaption
                    elide: Text.ElideRight
                }
            }
            Text {
                text: qsTr("Port")
                color: Theme.textSecondary
                font.pixelSize: Theme.fontSmall
            }
            StyledField {
                id: portField
                Layout.preferredWidth: 84
                text: klog.port
                horizontalAlignment: Text.AlignHCenter
                font.family: Theme.fontMono
                inputMethodHints: Qt.ImhDigitsOnly
                validator: IntValidator { bottom: 1; top: 65535 }
                ToolTip.visible: portHover.hovered
                ToolTip.delay: 600
                ToolTip.text: qsTr("klogsrv and GoldHEN: %1 · etaHEN: %2").arg(klog.defaultPort).arg(klog.etaHenPort)
                HoverHandler { id: portHover }
                onEditingFinished: {
                    if (acceptableInput)
                        klog.port = parseInt(text)
                    text = Qt.binding(function() { return klog.port })
                }
            }
            StyledButton {
                chip: true
                text: klog.port === klog.etaHenPort ? String(klog.defaultPort) : String(klog.etaHenPort)
                ToolTip.visible: hovered
                ToolTip.delay: 600
                ToolTip.text: klog.port === klog.etaHenPort ? qsTr("Use klogsrv's and GoldHEN's port")
                                                            : qsTr("Use etaHEN's port")
                onClicked: klog.port = (klog.port === klog.etaHenPort ? klog.defaultPort : klog.etaHenPort)
            }
            StyledButton {
                primary: !klog.active
                iconName: klog.active ? "power" : "plug"
                minimumWidth: 128
                text: klog.active ? qsTr("Disconnect") : qsTr("Connect")
                enabled: klog.active || klog.address.length > 0
                onClicked: klog.active ? klog.stop() : klog.start()
            }
        }
    }

    // The tools over the lines: search on the left, the flow on the right.
    Plate {
        Layout.fillWidth: true
        Layout.leftMargin: Theme.dialogMargin
        Layout.rightMargin: Theme.dialogMargin
        Layout.preferredHeight: toolRow.implicitHeight + 12
        radius: height / 2
        color: Theme.light ? Qt.rgba(1, 1, 1, 0.45) : Qt.rgba(1, 1, 1, 0.045)

        RowLayout {
            id: toolRow
            // Room for "Only matching lines" in words: counted with them, so
            // folding them does not unfold them again.
            readonly property bool roomy: width >= implicitWidth
                                          + (onlyMatching.text.length > 0 ? 0
                                             : onlyMatchingMetrics.advanceWidth + onlyMatching.iconSize
                                               + Theme.space2 + 2 * Theme.space3 - Theme.chipHeight)
            anchors.fill: parent
            anchors.leftMargin: 6
            anchors.rightMargin: 16
            spacing: 8
            TextMetrics {
                id: onlyMatchingMetrics
                font: Theme.typeChip
                text: onlyMatching.label
            }
            StyledField {
                id: searchField
                Layout.fillWidth: true
                Layout.minimumWidth: 160
                Layout.maximumWidth: 300
                leftPadding: 38
                placeholderText: qsTr("search the console's log")
                text: klog.search
                onTextChanged: klog.search = text
                Keys.onReturnPressed: (event) => panel.goToMatch(!(event.modifiers & Qt.ShiftModifier))
                Keys.onEnterPressed: (event) => panel.goToMatch(!(event.modifiers & Qt.ShiftModifier))
                Keys.onUpPressed: panel.goToMatch(false)
                Keys.onDownPressed: panel.goToMatch(true)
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
                iconName: "arrow-up"
                enabled: klog.matchCount > 0
                Accessible.name: qsTr("Previous match")
                ToolTip.visible: hovered
                ToolTip.delay: 600
                ToolTip.text: qsTr("Previous match")
                onClicked: panel.goToMatch(false)
            }
            StyledButton {
                chip: true
                iconName: "arrow-down"
                enabled: klog.matchCount > 0
                Accessible.name: qsTr("Next match")
                ToolTip.visible: hovered
                ToolTip.delay: 600
                ToolTip.text: qsTr("Next match")
                onClicked: panel.goToMatch(true)
            }
            Text {
                visible: klog.search.length > 0
                text: qsTr("Matches: %1").arg(klog.matchCount)
                color: klog.matchCount > 0 ? Theme.textSecondary : Theme.warn
                font.pixelSize: Theme.fontCaption
            }
            StyledButton {
                id: onlyMatching
                readonly property string label: qsTr("Only matching lines")
                chip: true
                iconName: "filter"
                // Its icon alone when the row is short (pt-PT): the words in the tooltip.
                text: toolRow.roomy ? label : ""
                Accessible.name: label
                ToolTip.visible: hovered && text.length === 0
                ToolTip.text: label
                primary: klog.filterOnly
                enabled: klog.search.length > 0 || klog.filterOnly
                onClicked: klog.filterOnly = !klog.filterOnly
            }
            Item { Layout.fillWidth: true }
            StyledButton {
                chip: true
                iconName: klog.paused ? "play" : "pause"
                primary: klog.paused
                text: klog.paused
                      ? (klog.waitingLines > 0 ? qsTr("Resume (%1 waiting)").arg(klog.waitingLines) : qsTr("Resume"))
                      : qsTr("Pause")
                onClicked: klog.paused = !klog.paused
            }
            StyledButton {
                chip: true
                iconName: "trash"
                text: qsTr("Clear")
                enabled: klog.lineCount > 0 || klog.waitingLines > 0
                onClicked: {
                    panel.currentMatch = -1
                    klog.clear()
                }
            }
            Rectangle { Layout.preferredWidth: 1; Layout.preferredHeight: 20; color: Theme.glassEdge }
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
        Layout.leftMargin: Theme.dialogMargin
        Layout.rightMargin: Theme.dialogMargin
        Layout.bottomMargin: 4
        sunken: true
        radius: Theme.radius

        ListView {
            id: items
            anchors.fill: parent
            anchors.margins: 12
            anchors.rightMargin: 6
            clip: true
            model: klog.lines
            boundsBehavior: Flickable.StopAtBounds
            reuseItems: true
            ScrollBar.vertical: ScrollBar { }

            // Scrolling up by hand stops following the tail; back at the
            // bottom, it follows again.
            onMovementEnded: panel.followTail = atYEnd

            delegate: Rectangle {
                id: row
                required property int index
                required property string text
                required property bool match
                required property bool selected
                width: items.width - 10
                implicitHeight: line.implicitHeight + 2
                radius: 4
                color: row.selected ? Theme.alpha(Theme.accent, Theme.light ? 0.22 : 0.30)
                     : row.index === panel.currentMatch ? Theme.alpha(Theme.warn, 0.30)
                     : row.match ? Theme.alpha(Theme.warn, Theme.light ? 0.12 : 0.14)
                     : "transparent"
                Text {
                    id: line
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.leftMargin: 4
                    anchors.rightMargin: 4
                    anchors.verticalCenter: parent.verticalCenter
                    text: row.text.length > 0 ? row.text : " "
                    textFormat: Text.PlainText
                    color: Theme.text
                    font.family: Theme.fontMono
                    font.pixelSize: Theme.fontCaption
                    lineHeight: 1.1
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

        // Empty: a faint icon and what to do.
        Column {
            anchors.centerIn: parent
            width: Math.min(parent.width - 60, 460)
            visible: items.count === 0
            spacing: 10
            Icon {
                anchors.horizontalCenter: parent.horizontalCenter
                name: "terminal"
                size: 22
                color: Theme.alpha(Theme.textSecondary, 0.6)
            }
            Text {
                width: parent.width
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.WordWrap
                text: klog.filterOnly && klog.lineCount > 0
                      ? qsTr("No line holds \"%1\".").arg(klog.search)
                      : klog.state === "connected"
                        ? qsTr("Connected. Waiting for the console to write something.")
                        : qsTr("Connect to see the console's kernel log as it is written. A klog server must be running on the console (klogsrv, GoldHEN's or etaHEN's).")
                color: Theme.textSecondary
                font.pixelSize: Theme.fontSmall
            }
        }

        // Paused with lines waiting: say so over the bottom of the well.
        Rectangle {
            anchors.horizontalCenter: parent.horizontalCenter
            anchors.bottom: parent.bottom
            anchors.bottomMargin: 12
            visible: klog.paused
            width: pausedText.implicitWidth + 28
            height: 28
            radius: 14
            color: Theme.alpha(Theme.warn, Theme.light ? 0.85 : 0.9)
            Text {
                id: pausedText
                anchors.centerIn: parent
                text: klog.waitingLines > 0 ? qsTr("Paused, lines waiting: %1").arg(klog.waitingLines)
                                            : qsTr("Paused")
                color: Theme.textOnHen
                font.pixelSize: Theme.fontSmall
                font.weight: Font.DemiBold
            }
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
