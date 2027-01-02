// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The console everything goes to, at the left of the toolbar: a pill with
// its kind in a badge, its name, its address, its jailbreak tag and its
// state in the one word and icon the card and the status line use
// (Theme.stateWord), then a chevron. A click opens the list of saved
// consoles to switch to another (and a way to the consoles page).
//
// * compact (a narrow toolbar): the kind, the name and the state's icon.
// * No console saved: "Add console", which opens the Add console dialog.
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

Item {
    id: chip

    signal showConsoles()

    property bool compact: false

    readonly property bool hasConsole: app.consoleAddress.length > 0 && app.consoles.length > 0
    // Why another console cannot be chosen now ("" when it can).
    property string block: ""
    readonly property string mood: window.consoleMood
    readonly property bool connected: mood === "ready"
    readonly property bool ftpUp: app.ftpState === "available"
    readonly property string jailbreak: ftpUp ? (app.jailbreaks[app.consoleAddress] || "") : ""
    readonly property string henVersion: jailbreak.length > 0 ? (app.henVersions[app.consoleAddress] || "") : ""
    // "GoldHEN 2.4b18", or the name alone when its version is not known.
    readonly property string henLabel: henVersion.length > 0 ? jailbreak + " " + henVersion : jailbreak
    readonly property string henNote: jailbreak.length > 0 ? (app.jailbreakNotes[app.consoleAddress] || "") : ""
    readonly property string firmware: connected ? app.consoleFirmware : ""
    // "PS4", "PS5", or "PS" while it is not known, for the badge.
    readonly property string kind: {
        for (var i = 0; i < app.consoles.length; ++i) {
            var c = app.consoles[i]
            if (c.address === app.consoleAddress)
                return c.type === "ps5" ? "PS5" : c.type === "ps4" ? "PS4" : "PS"
        }
        return "PS"
    }
    // The name's room: the rest of the chip keeps its size.
    readonly property int nameRoom: Theme.sideNavWidth - Theme.space8

    implicitWidth: row.implicitWidth + row.x + (hasConsole ? Theme.space3 : Theme.space4)
    implicitHeight: Theme.toolbarGroupHeight

    readonly property string tip: (!chip.hasConsole ? qsTr("No console saved yet. Click to add one.")
        : !chip.connected
        ? qsTr("%1 (%2) is not answering. Click to look for it again.").arg(app.consoleName).arg(app.consoleAddress)
        : chip.ftpUp
        ? qsTr("Connected to %1 (%2) — %3: sending and installing work.")
            .arg(app.consoleName).arg(app.consoleAddress).arg(chip.jailbreak.length > 0 ? chip.henLabel : qsTr("FTP"))
        : qsTr("%1 (%2) answers, but has no FTP: Remote Play works; sending and installing need a jailbreak.")
            .arg(app.consoleName).arg(app.consoleAddress))
        + (chip.firmware.length > 0 ? "\n" + qsTr("Firmware %1.").arg(chip.firmware) : "")
        + (chip.henNote.length > 0 ? "\n" + chip.henNote
           : chip.jailbreak.length > 0 && chip.henVersion.length === 0
           ? "\n" + qsTr("%1 does not say its version over the network.").arg(chip.jailbreak) : "")

    // The pill: the secondary button's fill and edge, washed under the pointer.
    Rectangle {
        anchors.fill: parent
        radius: height / 2
        color: Theme.buttonSecondaryFill
        border.width: Theme.hairline
        border.color: Theme.buttonSecondaryEdge
        Rectangle {
            anchors.fill: parent
            radius: height / 2
            color: mouse.pressed ? Theme.pressedFill : Theme.hoverFill
            opacity: mouse.containsMouse ? 1 : 0
            Behavior on opacity { NumberAnimation { duration: Theme.fast } }
        }
    }

    RowLayout {
        id: row
        x: chip.hasConsole ? Theme.space1 : Theme.space3
        anchors.verticalCenter: parent.verticalCenter
        width: Math.max(0, Math.min(implicitWidth, chip.width - x - (chip.hasConsole ? Theme.space3 : Theme.space4)))
        spacing: chip.hasConsole ? Theme.space3 : Theme.space2

        // No console yet: "+ Add console".
        Icon {
            visible: !chip.hasConsole
            name: "plus"
            size: Theme.iconControl
            color: Theme.buttonSecondaryText
        }
        Text {
            textFormat: Text.PlainText
            visible: !chip.hasConsole
            text: qsTr("Add console")
            color: Theme.buttonSecondaryText
            font: Theme.typeLabel
        }

        // The kind, in a badge on the selection fill.
        Rectangle {
            visible: chip.hasConsole
            Layout.preferredWidth: Theme.toolbarGroupHeight - 2 * Theme.space1
            Layout.preferredHeight: Layout.preferredWidth
            radius: width / 2
            color: Theme.selectionFill
            border.width: Theme.hairline
            border.color: Theme.selectionEdge
            Text {
                textFormat: Text.PlainText
                anchors.centerIn: parent
                text: chip.kind
                color: Theme.selectionText
                font: Theme.typeChip
            }
        }

        ColumnLayout {
            visible: chip.hasConsole
            Layout.fillWidth: true
            Layout.maximumWidth: chip.nameRoom
            spacing: 0
            Text {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                Layout.maximumWidth: chip.nameRoom
                text: app.consoleName
                // A name from the console list: never markup.
                color: Theme.textPrimary
                font: Theme.typeBodyStrong
                elide: Text.ElideRight
            }
            Text {
                textFormat: Text.PlainText
                visible: !chip.compact
                text: app.consoleAddress
                color: Theme.textSecondary
                font: Theme.typeMonoSmall
            }
        }

        Tag {
            visible: chip.hasConsole && chip.jailbreak.length > 0 && !chip.compact
            text: chip.henLabel
            tone: "brass"
        }

        // The state: the same icon and word as the card and the status line.
        Row {
            visible: chip.hasConsole
            spacing: Theme.space1
            Icon {
                anchors.verticalCenter: parent.verticalCenter
                name: Theme.stateIcon(chip.mood)
                size: Theme.iconInline
                color: Theme.stateTone(chip.mood)
                spinning: chip.mood === "busy"
            }
            Text {
                textFormat: Text.PlainText
                visible: !chip.compact
                anchors.verticalCenter: parent.verticalCenter
                text: Theme.stateWord(chip.mood)
                color: Theme.stateText(chip.mood)
                font: Theme.typeChip
            }
        }

        Icon {
            visible: chip.hasConsole
            name: "chevron-down"
            size: Theme.iconControl
            color: Theme.textSecondary
        }
    }

    function press() {
        if (!chip.hasConsole)
            addDialog.open()
        else {
            chip.block = app.consoleSwitchBlock()
            picker.popup(0, chip.height + Theme.space2)
        }
    }
    MouseArea {
        id: mouse
        anchors.fill: parent
        hoverEnabled: true
        cursorShape: Qt.PointingHandCursor
        onClicked: chip.press()
    }
    Accessible.role: chip.hasConsole ? Accessible.ButtonMenu : Accessible.Button
    Accessible.name: chip.hasConsole ? app.consoleName + ", " + Theme.stateWord(chip.mood) : qsTr("Add console")
    Accessible.description: chip.tip
    Accessible.onPressAction: chip.press()
    activeFocusOnTab: true
    Keys.onReturnPressed: chip.press()
    Keys.onEnterPressed: chip.press()
    Keys.onSpacePressed: chip.press()
    FocusRing {
        visible: chip.activeFocus
    }
    ToolTip.visible: (mouse.containsMouse || chip.activeFocus) && !picker.visible
    ToolTip.delay: Theme.tooltipDelay
    ToolTip.text: chip.tip

    // The saved consoles: pick another to make it the one in use.
    Menu {
        id: picker
        objectName: "consolePicker"
        topPadding: Theme.space2
        bottomPadding: Theme.space2
        // As wide as its widest shown item, so no item is cut; a really long
        // console name past the cap is elided.
        readonly property real widest: {
            var w = 0
            for (var i = 0; i < count; ++i) {
                var item = itemAt(i)
                if (item && item.visible && item.naturalWidth !== undefined)
                    w = Math.max(w, item.naturalWidth)
            }
            return w
        }
        background: Plate {
            implicitWidth: Math.min(Theme.dialogMedium, Math.max(picker.widest, chip.width,
                                                                 chip.block.length > 0 ? Theme.listRowWidth : 0))
            level: "overlay"
            radius: Theme.radiusCard
        }

        // Any of them, also during a Remote Play session: the session stays
        // on its console, and the one chosen here is the one FTP, the
        // installer and the pages use.
        Repeater {
            model: app.consoles
            delegate: StyledMenuItem {
                required property var modelData
                text: modelData.name + "  ·  " + modelData.address
                      + (window.inSession(modelData.address) ? "  ·  " + qsTr("Remote Play") : "")
                iconName: modelData.active ? "check" : (modelData.type === "ps5" ? "monitor" : "gamepad")
                enabled: modelData.active || chip.block.length === 0
                // Closed first: choosing rebuilds this list under the menu.
                onTriggered: {
                    picker.close()
                    if (!modelData.active)
                        app.selectConsole(modelData.address)
                }
            }
        }
        StyledMenuItem {
            visible: chip.block.length > 0
            height: visible ? implicitHeight : 0
            enabled: false
            text: chip.block
        }
        MenuSeparator {
            contentItem: Rectangle { implicitHeight: Theme.hairline; color: Theme.divider }
        }
        StyledMenuItem {
            text: qsTr("Check the services now")
            iconName: "refresh"
            onTriggered: app.checkServicesNow()
        }
        StyledMenuItem {
            text: qsTr("Show the consoles")
            iconName: "monitor"
            onTriggered: chip.showConsoles()
        }
        // A registration made here, handed to OrbisLinkTV over the LAN.
        StyledMenuItem {
            objectName: "sendToTvItem"
            // Read by --print-diagnostics (`visible` is false while the menu is closed).
            readonly property bool offered: typeof transfer !== "undefined" && transfer !== null
            visible: offered
            height: visible ? implicitHeight : 0
            text: qsTr("Send the registration to a TV…") + "  ·  " + qsTr("Experimental")
            iconName: "cast"
            onTriggered: transferDialog.open()
        }
    }

    TransferDialog { id: transferDialog }
    AddConsoleDialog { id: addDialog }
}
