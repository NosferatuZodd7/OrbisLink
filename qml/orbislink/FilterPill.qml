// SPDX-License-Identifier: AGPL-3.0-or-later
//
// A filter of a list as a pill (the store's and the payloads' filters): its
// name, an optional icon and count, lit when chosen (as a chosen segment); a tooltip with `tip`. 28 px, the size of a segment.
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic

Rectangle {
    id: pill
    property string text: ""
    property string iconName: ""
    property string count: ""
    property bool chosen: false
    property string tip: ""
    signal clicked()

    implicitWidth: Math.ceil(pillRow.implicitWidth) + 2 * Theme.space3
    implicitHeight: Theme.chipHeight
    radius: Theme.corner(height)
    readonly property bool solid: chosen && Theme.solidChoice
    color: solid ? Theme.accent : chosen ? Theme.selectionFill : "transparent"
    border.width: solid ? 0 : chosen ? 2 * Theme.hairline : Theme.hairline
    border.color: chosen ? Theme.selectionEdge : Theme.strokeSubtle
    Behavior on color { ColorAnimation { duration: Theme.fast } }

    activeFocusOnTab: true
    Accessible.role: Accessible.Button
    Accessible.name: text
    Accessible.onPressAction: clicked()
    Keys.onSpacePressed: clicked()
    Keys.onReturnPressed: clicked()
    ToolTip.visible: pillHover.hovered && tip.length > 0
    ToolTip.text: tip
    ToolTip.delay: Theme.tooltipDelay

    HoverHandler { id: pillHover; cursorShape: Qt.PointingHandCursor }
    TapHandler { onTapped: pill.clicked() }

    Rectangle {
        anchors.fill: parent
        radius: Theme.corner(height)
        color: Theme.hoverFill
        visible: pillHover.hovered && !pill.chosen
    }
    FocusRing {
        visible: pill.activeFocus
    }

    Row {
        id: pillRow
        x: Math.round((parent.width - width) / 2)
        y: Math.round((parent.height - height) / 2)
        spacing: Theme.space1 + 2
        Icon {
            visible: pill.iconName.length > 0
            anchors.verticalCenter: parent.verticalCenter
            name: pill.iconName
            size: Theme.iconInline
            color: pill.solid ? Theme.onAccent : pill.chosen ? Theme.textPrimary : Theme.textSecondary
        }
        Text {
            textFormat: Text.PlainText
            anchors.verticalCenter: parent.verticalCenter
            text: pill.text
            color: pill.solid ? Theme.onAccent : pill.chosen ? Theme.selectionText : Theme.textPrimary
            font: Theme.typeChip
        }
        Text {
            textFormat: Text.PlainText
            visible: pill.count.length > 0
            anchors.verticalCenter: parent.verticalCenter
            text: pill.count
            color: pill.solid ? Theme.onAccent : Theme.textSecondary
            font: Theme.typeMonoSmall
        }
    }
}
