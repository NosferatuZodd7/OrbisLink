// SPDX-License-Identifier: AGPL-3.0-or-later
//
// A divider: one device pixel in the divider colour, centred in its height.
// `star` and `tone` are kept for the callers that set them; the star is no
// longer drawn (no decoration on a divider).
import QtQuick

Item {
    id: rule

    property color tone: Theme.divider
    property bool star: false

    implicitHeight: 12
    implicitWidth: 200

    Rectangle {
        y: Math.round((parent.height - height) / 2)
        width: parent.width
        height: Theme.hairline
        color: rule.tone
    }
}
