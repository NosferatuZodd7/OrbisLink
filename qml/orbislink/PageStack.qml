// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Pages in one place, the one at currentIndex shown.
//
// Not a StackLayout: on Qt 6.4 that gives a page its size only as it is first
// shown, and a row in it whose icon came or went before then keeps its old
// places (the icon over the text, or a hole where it was).
import QtQuick

Item {
    id: stack
    property int currentIndex: 0

    Component.onCompleted: Array.from(children).forEach((page, index) => {
        page.anchors.fill = stack
        page.visible = Qt.binding(() => stack.currentIndex === index)
    })
}
