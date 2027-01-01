// SPDX-License-Identifier: AGPL-3.0-or-later
//
// A page of the app (Games, the store, the save vault, payloads) over the
// Remote Play picture, so the game stays on screen while it is used: a panel
// sized for the room there is, its opacity chosen with a slider — never so
// faint that it cannot be read (app.overlayMinOpacity) — and over it a bar
// with the page's name, that slider and the ✕, always a step clearer than
// the panel so it can be found even when the panel is faint. The page itself
// is the very same one the window shows otherwise: Main.qml moves it in here
// (`slot`) while the overlay is open, and gives this the picture's box.
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic
import QtQuick.Layouts

FocusScope {
    id: overlay

    // What it shows ("games", "store", "saves", "payloads"; "" for nothing).
    property string section: ""
    property string title: ""
    property string iconName: ""
    // Where the page goes.
    readonly property Item slot: page
    // The opacity while the slider is dragged; kept (app.setOverlayOpacity)
    // when it is let go.
    property real shownOpacity: app.overlayOpacity
    readonly property real contentOpacity: Math.min(1, shownOpacity + 0.15)
    // The bar is never fainter than the page, so it can always be found.
    readonly property real barOpacity: Math.min(1, Math.max(0.92, shownOpacity + 0.25))

    signal closed()

    visible: section.length > 0
    // The pages share the slot: each opens at its top, once it has taken the
    // focus (which scrolls to what has it).
    onSectionChanged: Qt.callLater(function () { holder.contentY = 0 })

    // The panel: most of the picture's width on a narrow window, a
    // comfortable reading width on a wide one; the height the picture
    // leaves under the bar. Its fill follows the slider; what is written on
    // it stays a step clearer, so the words keep standing out from the game.
    Item {
        id: panel
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.top: bar.bottom
        anchors.topMargin: Theme.space2
        anchors.bottom: parent.bottom
        anchors.bottomMargin: Theme.space2
        width: Math.round(Math.min(parent.width - 2 * Theme.space2,
                                   Math.max(Math.min(720, parent.width - 2 * Theme.space2),
                                            parent.width * 0.74)))
        clip: true

        Rectangle {
            anchors.fill: parent
            radius: Theme.radiusPane
            // Solid: how much of the picture shows through is the slider's alone.
            color: Theme.surfaceContent
            border.width: Theme.hairline
            border.color: Theme.strokeSubtle
            opacity: overlay.shownOpacity
        }

        // Clicks on the panel stay on it (the picture under it is not touched).
        MouseArea {
            anchors.fill: parent
            acceptedButtons: Qt.AllButtons
            onWheel: (wheel) => wheel.accepted = true
        }

        PageSlot {
            id: holder
            anchors.fill: parent
            // The page draws no panel of its own over the picture (margins 0
            // there): the room around it on this plate is given here.
            // Less what a focus ring takes outside a card on the page's edge.
            readonly property int ringRoom: Theme.focusGap + Theme.focusWidth
            anchors.margins: Theme.space5 - ringRoom
            anchors.topMargin: Theme.space4 - ringRoom
            // Trophies' head is short: room for it and its state view, no more.
            // NOVA's scrolls itself.
            shortHeight: overlay.section === "nova" ? 0 : overlay.section === "trophies" ? 6 * Theme.space12 : Theme.pageShortHeight
            Item {
                id: page
                anchors.fill: parent
                anchors.margins: holder.ringRoom
            }
            ScrollBar.vertical: ThemedScrollBar {
                // In the panel's margin, clear of the page.
                parent: panel
                x: panel.width - width
                y: holder.y
                height: holder.height
            }
            opacity: overlay.contentOpacity
            // As one picture, so what overlaps inside does not show through itself.
            layer.enabled: opacity < 1
        }
    }

    // The bar: what is open, how see-through, and the way out: the page's
    // icon in a disc, the group label ("Over Remote Play") and the title, on
    // an overlay pill as tall as the toolbar.
    Plate {
        id: bar
        level: "overlay"
        anchors.top: parent.top
        anchors.topMargin: Theme.space2
        anchors.horizontalCenter: panel.horizontalCenter
        width: panel.width
        height: Theme.toolbarHeight
        radius: Theme.corner(height)
        opacity: overlay.barOpacity

        MouseArea {
            anchors.fill: parent
        }

        RowLayout {
            anchors.fill: parent
            anchors.leftMargin: Theme.space2
            anchors.rightMargin: Theme.space2
            spacing: Theme.space3

            // The page's icon in a disc.
            Rectangle {
                visible: overlay.iconName.length > 0
                implicitWidth: Theme.toolbarGroupHeight
                implicitHeight: Theme.toolbarGroupHeight
                radius: Theme.corner(width)
                color: Theme.buttonSecondaryFill
                border.width: Theme.hairline
                border.color: Theme.buttonSecondaryEdge
                Icon {
                    anchors.centerIn: parent
                    name: overlay.iconName
                    size: Theme.iconNav
                    color: Theme.textPrimary
                }
            }
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 0
                Eyebrow {
                    Layout.fillWidth: true
                    text: qsTr("Over Remote Play")
                }
                Text {
                    textFormat: Text.PlainText
                    Layout.fillWidth: true
                    text: overlay.title
                    color: Theme.textPrimary
                    font: Theme.typeCardTitle
                    elide: Text.ElideRight
                }
            }
            Rectangle {
                implicitWidth: Theme.hairline
                implicitHeight: Theme.chipHeight
                color: Theme.divider
                visible: bar.width > 520
            }
            Icon {
                name: "contrast"
                size: Theme.iconControl
                color: Theme.textSecondary
            }
            Slider {
                id: opacitySlider
                Layout.preferredWidth: Math.min(180, bar.width * 0.25)
                from: app.overlayMinOpacity
                to: 1
                stepSize: 0.01
                value: app.overlayOpacity
                onMoved: overlay.shownOpacity = value
                onPressedChanged: if (!pressed) app.setOverlayOpacity(value)
                Accessible.name: ToolTip.text
                ToolTip.visible: hovered || pressed
                ToolTip.delay: Theme.tooltipDelay
                ToolTip.text: qsTr("How opaque this page is over the picture")

                background: Rectangle {
                    x: opacitySlider.leftPadding
                    y: opacitySlider.topPadding + opacitySlider.availableHeight / 2 - height / 2
                    width: opacitySlider.availableWidth
                    height: Theme.space1
                    radius: Theme.corner(height)
                    color: Theme.trackFill
                    Rectangle {
                        width: opacitySlider.visualPosition * parent.width
                        height: parent.height
                        radius: Theme.corner(height)
                        color: Theme.progressFill
                    }
                }
                handle: Rectangle {
                    x: opacitySlider.leftPadding + opacitySlider.visualPosition * (opacitySlider.availableWidth - width)
                    y: opacitySlider.topPadding + opacitySlider.availableHeight / 2 - height / 2
                    width: Theme.space5
                    height: width
                    radius: Theme.corner(width)
                    // The knob in the primary's colours, as the switches' knobs are.
                    color: Theme.buttonPrimaryText
                    border.width: 2 * Theme.hairline
                    border.color: Theme.buttonPrimaryFill
                    FocusRing {
                        visible: opacitySlider.visualFocus
                    }
                }
                HoverHandler { cursorShape: Qt.PointingHandCursor }
            }
            Text {
                textFormat: Text.PlainText
                visible: bar.width > 520
                text: Math.round(overlay.shownOpacity * 100) + "%"
                color: Theme.textSecondary
                font: Theme.typeMonoSmall
                horizontalAlignment: Text.AlignRight
                Layout.preferredWidth: Theme.space10
            }
            StyledToolButton {
                iconName: "close"
                Accessible.name: ToolTip.text
                ToolTip.visible: hovered
                ToolTip.delay: Theme.tooltipDelay
                ToolTip.text: qsTr("Close (Esc) — back to the picture")
                onClicked: overlay.closed()
            }
        }
    }

    // A value changed elsewhere (another window, the settings) is followed.
    Connections {
        target: app
        function onSettingsChanged() {
            if (!opacitySlider.pressed)
                overlay.shownOpacity = app.overlayOpacity
        }
    }

    // Esc closes it, when nothing inside it took the key first (the
    // library's Esc goes up a folder before it gets here).
    Keys.onEscapePressed: overlay.closed()
}
