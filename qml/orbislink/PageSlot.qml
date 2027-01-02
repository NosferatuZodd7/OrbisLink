// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Where a page goes (its `contentItem`): the room there is. Beside the open
// transfers pane in a small window a page is narrow, its filters take more
// lines and its list would be left with none: there the page is as tall as it
// needs (Theme.pageShortHeight; three quarters of it for a page that is not
// narrow, in a low window) and scrolls as a whole.
import QtQuick
import QtQuick.Controls.Basic

Flickable {
    // 0 for a page whose head is short: its list keeps its room.
    property real shortHeight: Theme.pageShortHeight

    contentWidth: width
    contentHeight: Math.max(height, width < Theme.pageNarrow ? shortHeight : Math.round(shortHeight * 3 / 4))
    interactive: contentHeight > height
    boundsBehavior: Flickable.StopAtBounds
    clip: interactive
    ScrollBar.vertical: ThemedScrollBar { }
}
