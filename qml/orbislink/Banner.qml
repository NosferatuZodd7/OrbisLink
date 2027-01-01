// SPDX-License-Identifier: AGPL-3.0-or-later
//
// A message above what it concerns: the tone's fill and icon, one sentence
// (it wraps) and one way on (the children: a chip button), with an optional
// close. When the sentence and the action do not fit side by side, the
// action goes under the sentence, never past the edge. `details` (a raw
// error, as it came) is shown in a tooltip over the banner and read with it.
//
//   Banner {
//       tone: "warn"
//       text: qsTr("These apps are for a jailbroken console.")
//       StyledButton { chip: true; text: qsTr("Open Settings") }
//   }
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

Rectangle {
    id: banner

    // "info", "ok", "warn" or "error".
    property string tone: "info"
    property string text: ""
    property string details: ""
    property string iconName: tone === "ok" ? "check-circle" : tone === "warn" ? "warning"
                            : tone === "error" ? "circle-x" : "info"
    property bool closable: false
    default property alias actions: actionRow.data
    signal dismissed()

    readonly property color toneColor: tone === "ok" ? Theme.ok : tone === "warn" ? Theme.warn
                                     : tone === "error" ? Theme.error : Theme.info
    readonly property color toneText: tone === "ok" ? Theme.okText : tone === "warn" ? Theme.warnText
                                    : tone === "error" ? Theme.errorText : Theme.infoText
    // Where the accent names things a message is calm: the words in the normal ink, the tone in the icon and the edge.
    readonly property bool calm: Theme.accentLabels
    readonly property color toneFill: calm ? Theme.withAlpha(toneColor, 0.08) : tone === "ok" ? Theme.okFill : tone === "warn" ? Theme.warnFill
                                    : tone === "error" ? Theme.errorFill : Theme.infoFill

    // The text's column, and whether the action needs its own line.
    readonly property real textRoom: width - 2 * Theme.rowPadding - Theme.iconControl - Theme.space3
                                     - (closable ? Theme.chipHeight + Theme.space2 : 0)
    readonly property bool stacked: actionRow.implicitWidth > 0
                                    && textRoom - actionRow.implicitWidth - Theme.space3 < Theme.bannerTextMin

    implicitHeight: content.implicitHeight + 2 * Theme.space2
    radius: Theme.radiusRow
    color: calm && tone === "info" ? Theme.surfaceSunken : Theme.over(toneFill, Theme.surfaceRaised)
    border.width: Theme.hairline
    border.color: calm && tone === "info" ? Theme.strokeSubtle : Theme.withAlpha(toneColor, Theme.toneEdgeAlpha)

    Accessible.role: Accessible.AlertMessage
    Accessible.name: text
    Accessible.description: details

    HoverHandler { id: hover }
    ToolTip.visible: details.length > 0 && hover.hovered
    ToolTip.text: details
    ToolTip.delay: Theme.tooltipDelay

    GridLayout {
        id: content
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.leftMargin: Theme.rowPadding
        anchors.rightMargin: Theme.rowPadding
        anchors.verticalCenter: parent.verticalCenter
        columnSpacing: Theme.space3
        rowSpacing: Theme.space1

        Icon {
            Layout.row: 0
            Layout.column: 0
            Layout.alignment: Qt.AlignTop
            Layout.topMargin: Math.round((Math.max(Theme.chipHeight, Theme.lineBody) - height) / 2)
            name: banner.iconName
            size: Theme.iconControl
            color: banner.toneColor
        }
        Text {
            Layout.row: 0
            Layout.column: 1
            Layout.fillWidth: true
            Layout.alignment: Qt.AlignVCenter
            // On a chip's height, so one line sits level with the action.
            Layout.minimumHeight: Theme.chipHeight
            verticalAlignment: Text.AlignVCenter
            text: banner.text
            textFormat: Text.PlainText
            color: banner.calm ? Theme.textPrimary : banner.toneText
            font: Theme.typeBody
            lineHeightMode: Text.FixedHeight
            lineHeight: Theme.lineBody
            // Anywhere, when one word is longer than the line (a console's own words).
            wrapMode: Text.Wrap
        }
        // Beside the sentence, or on a line of its own under it.
        RowLayout {
            id: actionRow
            Layout.row: banner.stacked ? 1 : 0
            // Under the sentence; from the icon's edge when wider than it.
            readonly property bool wide: banner.stacked && implicitWidth > banner.textRoom
            Layout.column: wide ? 0 : banner.stacked ? 1 : 2
            Layout.columnSpan: wide ? 2 : 1
            Layout.alignment: Qt.AlignVCenter | Qt.AlignLeft
            // A layout in a layout fills by default: the sentence takes the room.
            Layout.fillWidth: false
            Layout.maximumWidth: banner.textRoom + (wide ? Theme.iconControl + Theme.space3 : 0)
            spacing: Theme.space2
        }
        StyledToolButton {
            Layout.row: 0
            Layout.column: banner.stacked ? 2 : 3
            Layout.alignment: Qt.AlignTop
            visible: banner.closable
            chip: true
            iconName: "close"
            Accessible.name: qsTr("Close")
            ToolTip.visible: hovered
            ToolTip.text: qsTr("Close")
            ToolTip.delay: Theme.tooltipDelay
            onClicked: banner.dismissed()
        }
    }
}
