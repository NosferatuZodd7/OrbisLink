// SPDX-License-Identifier: AGPL-3.0-or-later
//
// A menu hung from its button: under it, or above it when `above` is set (a
// bar at the foot) or the window has no room below; never over it, and clear
// of the window's edge. Placed by its real height, which is only known once
// the menu has been open: popup() with implicitHeight is wrong the first time.
//
// As wide as its background asks, or as its widest row, so no row is cut;
// past `maximumWidth` (a really long console name), or the room beside its
// button, the row is elided.
//
//     onClicked: menu.openFrom(button)
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Window

Menu {
    id: control
    property bool above: false
    property real gap: Theme.space1
    property real maximumWidth: Theme.dialogMedium
    readonly property real widest: {
        var w = 0
        for (var i = 0; i < count; ++i) {
            var item = itemAt(i)
            if (item && item.visible && item.naturalWidth !== undefined)
                w = Math.max(w, Math.ceil(item.naturalWidth))
        }
        return w
    }
    readonly property real widthLimit: !beside ? maximumWidth
        : Math.min(maximumWidth, Math.max(anchor.x, parent.Window.width - anchor.x - parent.width) - gap - margins)
    implicitWidth: Math.min(widthLimit, Math.max(implicitBackgroundWidth, widest))
    // The button's place in the window, read as the menu opens.
    property point anchor

    function openFrom(button) {
        parent = button
        anchor = button.mapToItem(null, 0, 0)
        open()
    }

    readonly property bool fitsAbove: anchor.y - gap - height >= margins
    readonly property bool fitsBelow: parent !== null
        && anchor.y + parent.height + gap + height + margins <= parent.Window.height
    // Taller than the room on either side of its button (a low window): beside it.
    readonly property bool beside: parent !== null && !fitsAbove && !fitsBelow
    x: !beside ? 0 : anchor.x - gap - width >= margins ? -width - gap : parent.width + gap
    y: above || (!fitsBelow && fitsAbove) ? -height - gap : parent ? parent.height + gap : 0
    margins: Theme.space3
    topPadding: Theme.space2
    bottomPadding: Theme.space2
    background: Plate { implicitWidth: Theme.listRowWidth; level: "overlay" }
}
