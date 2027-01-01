// SPDX-License-Identifier: AGPL-3.0-or-later
//
// A small colour picker: a saturation/brightness square, a hue strip,
// the hex code and the suggested colours (the logo's, the states', then the
// surfaces and ink). Every change is reported at once (picked), so what it
// colours changes while choosing. On the overlay surface, as the menus are.
// Its literal colours are its own subject: the pure hues of the strip and
// the white and black ramps of the square.
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import "Tokens.mjs" as Tokens

Popup {
    id: picker

    property color color: Theme.accent
    signal picked(color value)

    // Kept apart from `color`: a grey has no hue of its own, and dragging
    // through it must not throw the hue strip back to red.
    property real hue: 0
    property real saturation: 0
    property real brightness: 1

    function load(value) {
        color = value
        var c = Qt.color(value)
        if (c.hsvHue >= 0)
            hue = c.hsvHue
        saturation = c.hsvSaturation
        brightness = c.hsvValue
        hexField.text = c.toString().toUpperCase()
    }
    function update() {
        color = Qt.hsva(hue, saturation, brightness, 1)
        hexField.text = color.toString().toUpperCase()
        picked(color)
    }

    // The Orbis colours: accents, primaries, states, then surfaces and ink.
    readonly property var suggestions: {
        var d = Tokens.TOKENS.dark, l = Tokens.TOKENS.light, g = Tokens.TOKENS.graphite
        return [d.accent, l.accent, d.buttonPrimaryFill, l.buttonPrimaryFill, d.selectionEdge, d.ok,
                d.warn, d.error, d.surfaceRaised, g.surfaceRaised, l.backdropBase, l.textPrimary]
    }

    width: 272
    padding: Theme.space4
    // Never past the window's edges (nor under the taskbar).
    margins: Theme.space3
    modal: false
    // With the focus, Esc closes only the picker and not the window under it.
    focus: true
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside

    background: Plate { level: "overlay"; radius: Theme.radiusCard }

    contentItem: ColumnLayout {
        spacing: Theme.space3

        Eyebrow { text: qsTr("Pick a colour") }

        // Saturation left to right, brightness bottom to top.
        Rectangle {
            id: field
            Layout.fillWidth: true
            Layout.preferredHeight: 150
            radius: Theme.radiusRow
            color: Qt.hsva(picker.hue, 1, 1, 1)
            clip: true
            Rectangle {
                anchors.fill: parent
                radius: parent.radius
                gradient: Gradient {
                    orientation: Gradient.Horizontal
                    GradientStop { position: 0.0; color: "#FFFFFFFF" }
                    GradientStop { position: 1.0; color: "#00FFFFFF" }
                }
            }
            Rectangle {
                anchors.fill: parent
                radius: parent.radius
                gradient: Gradient {
                    GradientStop { position: 0.0; color: "#00000000" }
                    GradientStop { position: 1.0; color: "#FF000000" }
                }
            }
            Rectangle {
                x: Math.round(picker.saturation * field.width - width / 2)
                y: Math.round((1 - picker.brightness) * field.height - height / 2)
                width: Theme.space4
                height: width
                radius: Theme.corner(width)
                color: picker.color
                border.width: 2
                border.color: "#FFFFFF"
            }
            MouseArea {
                anchors.fill: parent
                cursorShape: Qt.CrossCursor
                function set(mouse) {
                    picker.saturation = Math.max(0, Math.min(1, mouse.x / width))
                    picker.brightness = Math.max(0, Math.min(1, 1 - mouse.y / height))
                    picker.update()
                }
                onPressed: (mouse) => set(mouse)
                onPositionChanged: (mouse) => { if (pressed) set(mouse) }
            }
        }

        // The hue strip.
        Rectangle {
            id: hueStrip
            Layout.fillWidth: true
            Layout.preferredHeight: Theme.space3 + 2
            radius: Theme.corner(height)
            gradient: Gradient {
                orientation: Gradient.Horizontal
                GradientStop { position: 0.0; color: "#FF0000" }
                GradientStop { position: 0.17; color: "#FFFF00" }
                GradientStop { position: 0.33; color: "#00FF00" }
                GradientStop { position: 0.5; color: "#00FFFF" }
                GradientStop { position: 0.67; color: "#0000FF" }
                GradientStop { position: 0.83; color: "#FF00FF" }
                GradientStop { position: 1.0; color: "#FF0000" }
            }
            Rectangle {
                x: Math.round(picker.hue * hueStrip.width - width / 2)
                anchors.verticalCenter: parent.verticalCenter
                width: Theme.space5
                height: width
                radius: Theme.corner(width)
                color: Qt.hsva(picker.hue, 1, 1, 1)
                border.width: 2
                border.color: "#FFFFFF"
            }
            MouseArea {
                anchors.fill: parent
                anchors.margins: -Theme.space2
                cursorShape: Qt.PointingHandCursor
                function set(mouse) {
                    picker.hue = Math.max(0, Math.min(0.999, (mouse.x - Theme.space2) / hueStrip.width))
                    picker.update()
                }
                onPressed: (mouse) => set(mouse)
                onPositionChanged: (mouse) => { if (pressed) set(mouse) }
            }
        }

        // The code, for whoever knows the exact colour.
        RowLayout {
            Layout.fillWidth: true
            spacing: Theme.space2
            Rectangle {
                Layout.preferredWidth: Theme.controlHeight
                Layout.preferredHeight: Theme.controlHeight
                radius: Theme.corner(width)
                color: picker.color
                border.width: Theme.hairline
                border.color: Theme.strokeControl
            }
            StyledField {
                id: hexField
                Layout.fillWidth: true
                mono: true
                maximumLength: 7
                validator: RegularExpressionValidator { regularExpression: /#?[0-9A-Fa-f]{0,6}/ }
                onTextEdited: {
                    var code = text.charAt(0) === "#" ? text : "#" + text
                    if (/^#[0-9A-Fa-f]{6}$/.test(code)) {
                        var c = Qt.color(code)
                        if (c.hsvHue >= 0)
                            picker.hue = c.hsvHue
                        picker.saturation = c.hsvSaturation
                        picker.brightness = c.hsvValue
                        picker.color = c
                        picker.picked(c)
                    }
                }
            }
        }

        // Suggestions: the logo's azure and violets, the states, then the
        // surfaces and the ink.
        Eyebrow {
            Layout.topMargin: 2
            text: qsTr("Suggestions")
        }
        GridLayout {
            Layout.fillWidth: true
            columns: 6
            rowSpacing: Theme.space2
            columnSpacing: Theme.space2
            Repeater {
                model: picker.suggestions
                Rectangle {
                    id: suggestion
                    required property string modelData
                    Layout.alignment: Qt.AlignHCenter
                    Layout.preferredWidth: Theme.chipHeight
                    Layout.preferredHeight: Theme.chipHeight
                    radius: Theme.corner(width)
                    color: modelData
                    border.width: swatchArea.containsMouse ? 2 * Theme.hairline : Theme.hairline
                    border.color: swatchArea.containsMouse ? Theme.textPrimary : Theme.strokeControl
                    activeFocusOnTab: true
                    Keys.onSpacePressed: swatchArea.clicked(null)
                    Keys.onReturnPressed: swatchArea.clicked(null)
                    Accessible.role: Accessible.Button
                    Accessible.name: modelData
                    Accessible.onPressAction: swatchArea.clicked(null)
                    FocusRing { visible: suggestion.activeFocus }
                    MouseArea {
                        id: swatchArea
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: {
                            picker.load(parent.modelData)
                            picker.picked(picker.color)
                        }
                    }
                }
            }
        }
    }
}
