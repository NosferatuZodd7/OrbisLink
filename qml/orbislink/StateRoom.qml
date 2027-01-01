// SPDX-License-Identifier: AGPL-3.0-or-later
//
// A StateView in the place of a list: centred in it, scrolled when a low
// window has no room for all of it (the raw error open under "Details").
import QtQuick
import QtQuick.Controls.Basic

Flickable {
    id: room
    property alias kind: state.kind
    property alias iconName: state.iconName
    property alias title: state.title
    property alias text: state.text
    property alias details: state.details
    default property alias actions: state.actions

    contentWidth: width
    contentHeight: Math.max(height, state.height)
    interactive: contentHeight > height
    clip: true
    boundsBehavior: Flickable.StopAtBounds
    // "Details" opened past the foot: shown.
    onContentHeightChanged: contentY = state.detailsOpen ? contentHeight - height : 0
    ScrollBar.vertical: ThemedScrollBar {
        // Off, not AsNeeded, which would fade it out each time it opens.
        policy: room.contentHeight > room.height ? ScrollBar.AlwaysOn : ScrollBar.AlwaysOff
    }
    StateView {
        id: state
        x: Math.round((room.width - width) / 2)
        y: Math.max(0, Math.round((room.height - height) / 2))
        // Too low for the picture, its button would be cut.
        brief: room.height < 5 * Theme.space12
        width: Math.min(room.width - 2 * Theme.space4, Theme.stateViewWidth)
    }
}
