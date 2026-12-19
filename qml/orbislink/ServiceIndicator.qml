// SPDX-License-Identifier: AGPL-3.0-or-later
//
// A service of the console in use, in the toolbar: its name beside a small
// disc in the state's colour that carries the state's shape (a check, dots
// while checking, a cross, a dash), so it reads without the colour. It takes
// the keyboard and is named "<service>: <state>"; under the pointer or the
// keyboard a card says what the state means and what to do.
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

    readonly property color tone: Theme.stateColor(root.state_)
    readonly property bool up: root.state_ === "available"
    readonly property bool shown: hoverHandler.hovered || root.activeFocus
    // Its width with the name (the toolbar decides from it whether names fit).
    readonly property real fullWidth: Theme.space3 + Theme.iconControl + Theme.space2
                                      + Math.ceil(name.implicitWidth) + Theme.space3

    implicitWidth: compact ? Theme.space2 + Theme.iconControl + Theme.space1 + Theme.iconControl + Theme.space2
                           : fullWidth
    implicitHeight: Theme.chipHeight

    activeFocusOnTab: true
    Accessible.role: Accessible.StaticText
    Accessible.name: root.label + ": " + root.stateWord
    Accessible.description: root.hint

    Rectangle {
        anchors.fill: parent
        radius: height / 2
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
        // The state: a disc on its tone's fill, its shape in the tone.
        Rectangle {
            anchors.verticalCenter: parent.verticalCenter
            width: Theme.iconControl
            height: width
            radius: width / 2
            color: root.up ? Theme.okFill
                 : root.state_ === "checking" ? Theme.warnFill
                 : root.state_ === "unavailable" ? Theme.errorFill
                 : Theme.tagFill
            Icon {
                anchors.centerIn: parent
                name: root.up ? "check" : root.state_ === "checking" ? "more-horizontal"
                    : root.state_ === "unavailable" ? "close" : "minus"
                size: Theme.iconInline - Theme.space1
                color: root.tone
            }
        }
        Text {
            id: name
            visible: !root.compact
            anchors.verticalCenter: parent.verticalCenter
            text: root.label
            color: root.up ? Theme.textPrimary : Theme.textSecondary
            font: Theme.typeChip
        }
    }

    // In words, for the card and the accessible name.
    readonly property string stateWord: root.state_ === "available" ? qsTr("available")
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
                    anchors.verticalCenter: parent.verticalCenter
                    text: root.label
                    color: Theme.textPrimary
                    font: Theme.typeBodyStrong
                }
                Text {
                    anchors.verticalCenter: parent.verticalCenter
                    text: root.stateWord
                    color: root.up ? Theme.okText
                         : root.state_ === "checking" ? Theme.warnText
                         : root.state_ === "unavailable" ? Theme.errorText
                         : Theme.textSecondary
                    font: Theme.typeCaption
                }
            }
            Text {
                id: hintText
                visible: root.hint.length > 0
                width: tip.availableWidth
                text: root.hint
                color: Theme.textSecondary
                font: Theme.typeCaption
                wrapMode: Text.WordWrap
            }
        }
    }
    HoverHandler { id: hoverHandler }
}
