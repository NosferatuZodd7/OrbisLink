// SPDX-License-Identifier: AGPL-3.0-or-later
//
// A divider: one device pixel in the divider colour, centred in its height.
import QtQuick

Item {
    id: rule

    implicitHeight: 12
    implicitWidth: 200

    Rectangle {
        y: Math.round((parent.height - height) / 2)
        width: parent.width
        height: Theme.hairline
        color: Theme.divider
    }
}
