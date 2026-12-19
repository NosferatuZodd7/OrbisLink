// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The head of every page: the title and the page's own actions on one row
// (children, on the right, in the order given: at most one primary, then
// the rest), then the summary line under them across the whole width (it
// wraps, never "…"), then a divider. When the title and the actions do not
// fit side by side, the actions take a line of their own under the summary.
//
//   PageHeader {
//       title: qsTr("Games")
//       subtitle: qsTr("Every game on the console")
//       StyledButton { text: qsTr("Refresh") }
//   }
import QtQuick
import QtQuick.Layouts

Item {
    id: header

    // Kept for the pages that still set them, not shown: the title says it all.
    property string eyebrow: ""
    property string iconName: ""
    property string title: ""
    property string subtitle: ""
    // The divider under it; off where the page draws its own (tabs).
    property bool rule: true
    default property alias actions: actionRow.data

    Layout.fillWidth: true

    TextMetrics {
        id: titleMetrics
        text: header.title
        font: Theme.typeTitle
    }
    // The title's need (up to 240 px of it): past it the actions move down
    // instead of squeezing the title to a few letters.
    readonly property real titleNeed: header.title.length > 0
                                      ? Math.min(Math.ceil(titleMetrics.advanceWidth), Theme.pageTitleMin) + Theme.space4
                                      : 0
    readonly property bool stacked: header.width > 0 && actionRow.implicitWidth > 0 && header.title.length > 0
                                    && titleNeed + actionRow.implicitWidth > header.width

    // Placed by hand, every position a binding: a layout that gains and
    // loses a line as the page narrows can keep a stale height.
    readonly property real titleHeight: header.title.length > 0 ? titleText.implicitHeight : 0
    readonly property real topHeight: Math.max(titleHeight, stacked ? 0 : actionRow.implicitHeight)
    readonly property real summaryBottom: topHeight + (summary.visible ? Theme.space2 + summary.implicitHeight : 0)
    readonly property real contentBottom: summaryBottom + (stacked ? Theme.space3 + actionRow.implicitHeight : 0)
    implicitHeight: contentBottom + (rule ? Theme.space4 + divider.height : 0)

    ElideText {
        id: titleText
        visible: header.title.length > 0
        x: 0
        y: Math.round((header.topHeight - header.titleHeight) / 2)
        width: header.width - (header.stacked || actionRow.implicitWidth === 0 ? 0
                               : actionRow.implicitWidth + Theme.space4)
        text: header.title
        textFormat: Text.PlainText
        font: Theme.typeTitle
        Accessible.role: Accessible.Heading
    }
    Text {
        id: summary
        visible: header.subtitle.length > 0
        y: header.topHeight + Theme.space2
        width: header.width
        text: header.subtitle
        textFormat: Text.PlainText
        color: Theme.textSecondary
        font: Theme.typeBody
        lineHeightMode: Text.FixedHeight
        lineHeight: Theme.lineBody
        // Whole: a long translation takes another line, never "…".
        wrapMode: Text.WordWrap
    }
    // The actions: at the right of the title's row, or on a line of their
    // own under the summary, never wider than the page (the labels elide).
    RowLayout {
        id: actionRow
        width: Math.min(implicitWidth, header.width)
        x: header.stacked ? 0 : header.width - width
        y: header.stacked ? header.summaryBottom + Theme.space3
                          : Math.round((header.topHeight - implicitHeight) / 2)
        height: implicitHeight
        spacing: Theme.space2
    }

    EngravedRule {
        id: divider
        visible: header.rule
        y: header.contentBottom + Theme.space4
        width: header.width
    }
}
