// SPDX-License-Identifier: AGPL-3.0-or-later
//
// A service of the console in use, in the toolbar: its name beside its
// state's sign (StateMark.qml), so it reads without the colour. It takes
// the keyboard and is named "<service>: <state>"; under the pointer or the
// keyboard a card says what the state means and what to do. `opens`: a click,
// Enter or Space goes to its page.
// `compact`: the service's icon instead of its name (a narrow toolbar).
import QtQuick
import QtQuick.Controls.Basic

Item {
    id: root
    property string label: ""
    property string state_: "unknown"
    property string hint: ""
    property string iconName: ""
    property bool compact: false
    property bool opens: false
    signal clicked()

    readonly property bool up: root.state_ === "available"
    readonly property bool shown: hoverHandler.hovered || root.activeFocus
    // Its width with the name (the toolbar decides from it whether names fit).
    readonly property real fullWidth: Theme.space3 + Theme.iconControl + Theme.space2
                                      + Math.ceil(name.implicitWidth) + Theme.space3

    implicitWidth: compact ? Theme.space2 + Theme.iconControl + Theme.space1 + Theme.iconControl + Theme.space2
                           : fullWidth
    implicitHeight: Theme.chipHeight

    activeFocusOnTab: true
    Accessible.role: opens ? Accessible.Button : Accessible.StaticText
    Accessible.onPressAction: if (opens) clicked()
    Keys.onReturnPressed: (event) => press(event)
    Keys.onEnterPressed: (event) => press(event)
    Keys.onSpacePressed: (event) => press(event)
    function press(event) {
        event.accepted = opens
        if (opens)
            clicked()
    }
    TapHandler { enabled: root.opens; onTapped: root.clicked() }
    Accessible.name: root.label + ": " + root.stateWord
    Accessible.description: root.hint

    Rectangle {
        anchors.fill: parent
        radius: Theme.corner(height)
        color: Theme.hoverFill
        visible: hoverHandler.hovered
    }
    FocusRing {
        visible: root.activeFocus
    }

    Row {
        x: root.compact ? Theme.space2 : Theme.space3
        anchors.verticalCenter: parent.verticalCenter
        spacing: root.compact ? Theme.space1 : Theme.space2
        Icon {
            visible: root.compact && root.iconName.length > 0
            anchors.verticalCenter: parent.verticalCenter
            name: root.iconName
            size: Theme.iconControl
            color: root.up ? Theme.textPrimary : Theme.textSecondary
        }
        StateMark {
            anchors.verticalCenter: parent.verticalCenter
            state_: root.state_
        }
        Text {
            id: name
            textFormat: Text.PlainText
            visible: !root.compact
            anchors.verticalCenter: parent.verticalCenter
            text: root.label
            color: root.up ? Theme.textPrimary : Theme.textSecondary
            font: Theme.typeChip
        }
    }

    // In words, for the card and the accessible name.
    property string stateWord: root.state_ === "available" ? qsTr("available")
        : root.state_ === "checking" ? qsTr("checking…")
        : root.state_ === "unavailable" ? qsTr("not answering")
        : root.state_ === "not-applicable" ? qsTr("not running")
        : qsTr("not checked yet")

    // A small card under it: the name and its state in the state's colour,
    // then what it means and what to do.
    ToolTip {
        id: tip
        visible: root.shown
        delay: Theme.tooltipDelay
        x: Math.round((root.width - width) / 2)
        y: root.height + Theme.space2
        margins: Theme.space3
        padding: Theme.space3
        leftPadding: Theme.space4
        rightPadding: Theme.space4
        width: Math.min(Theme.listRowWidth, Math.max(titleRow.implicitWidth, hintText.implicitWidth) + leftPadding + rightPadding)

        background: Plate {
            level: "overlay"
            radius: Theme.radiusRow
        }
        enter: Transition {
            NumberAnimation { property: "opacity"; from: 0; to: 1; duration: Theme.fast }
        }

        contentItem: Column {
            spacing: Theme.space1
            Row {
                id: titleRow
                spacing: Theme.space2
                Text {
                    textFormat: Text.PlainText
                    anchors.verticalCenter: parent.verticalCenter
                    text: root.label
                    color: Theme.textPrimary
                    font: Theme.typeBodyStrong
                }
                Text {
                    textFormat: Text.PlainText
                    anchors.verticalCenter: parent.verticalCenter
                    text: root.stateWord
                    color: root.up ? Theme.okText
                         : root.state_ === "checking" || root.state_ === "silent" ? Theme.warnText
                         : root.state_ === "unavailable" ? Theme.errorText
                         : Theme.textSecondary
                    font: Theme.typeCaption
                }
            }
            Text {
                id: hintText
                textFormat: Text.PlainText
                visible: root.hint.length > 0
                width: tip.availableWidth
                text: root.hint
                color: Theme.textSecondary
                font: Theme.typeCaption
                wrapMode: Text.WordWrap
            }
        }
    }
    HoverHandler {
        id: hoverHandler
        cursorShape: root.opens ? Qt.PointingHandCursor : Qt.ArrowCursor
    }
}
