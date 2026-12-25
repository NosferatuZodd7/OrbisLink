// SPDX-License-Identifier: AGPL-3.0-or-later
//
// A page's actions side by side, on as many lines as they take in the width
// given (`maximumWidth`).
import QtQuick

Flow {
    id: flow

    property real maximumWidth: Infinity
    // What they take on one line (a Flow's own implicit width follows its width).
    readonly property real naturalWidth: {
        var wide = 0
        for (var i = 0; i < children.length; ++i)
            if (children[i].visible)
                wide += children[i].width + (wide > 0 ? spacing : 0)
        return Math.ceil(wide)
    }

    width: Math.min(naturalWidth, maximumWidth)
    spacing: Theme.space2
}
