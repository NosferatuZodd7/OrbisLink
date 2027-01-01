// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The looks at the foot of the sidebar: one segmented control of icon
// segments (Graphite, Glass, Light, Orbit, Tactical, and the themes
// with a scene), one click each, and beside it
// the custom-look button. In a row, or a column when the sidebar is folded.
// A plain look sets the custom colours aside; the custom look brings back
// the chosen saved look (or the colours set aside). Orbit keeps the palette
// in use, and the scenes' segment the theme in use (Settings → Appearance
// has them all).
import QtQuick
import QtQuick.Controls.Basic

Grid {
    id: switcher

    // No custom look yet: the Appearance page should open.
    signal customRequested()

    // A column, for the folded sidebar.
    property bool vertical: false
    // No room for all: the first four (the rest is in Settings → Appearance).
    property bool few: false

    // The theme with a scene: the one in use, else the last that was.
    readonly property string scene: Theme.scene.length > 0 ? Theme.name : app.scene.theme
    readonly property var themes: few ? every.slice(0, 4) : every
    readonly property var every: [
        { name: "dark", icon: "moon", tip: qsTr("Graphite") },
        { name: "glass", icon: "droplet", tip: qsTr("Glass") },
        { name: "light", icon: "sun", tip: qsTr("Light") },
        { name: "orbit", icon: "orbit", tip: Theme.name === "orbit-indigo" ? qsTr("Orbit · Indigo") : qsTr("Orbit · Graphite") },
        { name: "tactical", icon: "hexagon", tip: qsTr("Tactical") },
        { name: "scene", icon: scene === "bloom" ? "rose" : "flame", tip: scene === "bloom" ? qsTr("Bloom") : qsTr("Ember") }
    ]
    // The segment of the theme in use.
    readonly property string here: Theme.orbit ? "orbit" : Theme.scene.length > 0 ? "scene" : Theme.name

    columns: vertical ? 1 : 2
    spacing: Theme.space2
    horizontalItemAlignment: Grid.AlignHCenter
    verticalItemAlignment: Grid.AlignVCenter

    SegmentedControl {
        id: looks
        vertical: switcher.vertical
        // In a row the segments share what the custom button leaves.
        segmentWidth: switcher.vertical ? 0
                      : Math.floor((switcher.width - custom.width - switcher.spacing - 2 * Theme.space1) / switcher.themes.length)
        model: switcher.themes
        // Main.qml applies the theme when the settings change; here it is only saved.
        onActivated: (index) => {
            const name = switcher.themes[index].name
            app.setTheme(name === switcher.here ? Theme.name
                         : name === "orbit" ? "orbit-graphite" : name === "scene" ? switcher.scene : name)
        }
    }
    // The look in use (none while the custom look is on), also after a change elsewhere.
    Binding {
        target: looks
        property: "currentIndex"
        value: app.customLook ? -1 : switcher.themes.findIndex((one) => one.name === switcher.here)
    }

    StyledToolButton {
        id: custom
        iconName: "sparkles"
        active: app.customLook
        ToolTip.visible: hovered
        ToolTip.delay: Theme.tooltipDelay
        ToolTip.text: app.activePreset.length > 0 ? qsTr("Custom look: %1").arg(app.activePreset)
                                                  : qsTr("Custom look (Settings → Appearance)")
        onClicked: {
            if (!app.applyCustomLook())
                switcher.customRequested()
        }
    }
}
