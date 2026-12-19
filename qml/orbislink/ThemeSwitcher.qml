// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The looks at the foot of the sidebar: one segmented control of four icon
// segments (Graphite, Glass, Light, Orbit), one click each, and beside it
// the custom-look button. In a row, or a column when the sidebar is folded.
// A plain look sets the custom colours aside; the custom look brings back
// the chosen saved look (or the colours set aside). Orbit keeps the palette
// in use (Settings → Appearance has both).
import QtQuick
import QtQuick.Controls.Basic

Grid {
    id: switcher

    // No custom look yet: the Appearance page should open.
    signal customRequested()

    // A column, for the folded sidebar.
    property bool vertical: false

    readonly property var themes: [
        { name: "dark", icon: "moon", tip: qsTr("Graphite") },
        { name: "glass", icon: "droplet", tip: qsTr("Glass") },
        { name: "light", icon: "sun", tip: qsTr("Light") },
        { name: "orbit", icon: "orbit", tip: Theme.name === "orbit-indigo" ? qsTr("Orbit · Indigo") : qsTr("Orbit · Graphite") }
    ]

    columns: vertical ? 1 : 2
    spacing: Theme.space2
    horizontalItemAlignment: Grid.AlignHCenter
    verticalItemAlignment: Grid.AlignVCenter

    SegmentedControl {
        id: looks
        vertical: switcher.vertical
        // In a row the four segments share what the custom button leaves.
        segmentWidth: switcher.vertical ? 0
                      : Math.floor((switcher.width - custom.width - switcher.spacing - 2 * Theme.space1) / 4)
        model: switcher.themes
        // Main.qml applies the theme when the settings change; here it is only saved.
        onActivated: (index) => app.setTheme(index < 3 ? switcher.themes[index].name
                                             : Theme.orbit ? Theme.name : "orbit-graphite")
    }
    // The look in use (none while the custom look is on), also after a change elsewhere.
    Binding {
        target: looks
        property: "currentIndex"
        value: app.customLook ? -1 : Theme.orbit ? 3 : ["dark", "glass", "light"].indexOf(Theme.name)
    }

    StyledToolButton {
        id: custom
        iconName: "sparkles"
        active: app.customLook
        ToolTip.visible: hovered
        ToolTip.delay: Theme.tooltipDelay
        ToolTip.text: app.activePreset.length > 0 ? qsTr("Custom look: %1").arg(app.activePreset)
                                                  : qsTr("Custom look (Settings → Personalisation)")
        onClicked: {
            if (!app.applyCustomLook())
                switcher.customRequested()
        }
    }
}
