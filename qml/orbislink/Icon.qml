// SPDX-License-Identifier: AGPL-3.0-or-later
//
// A line icon from the set in Icons.js, in any size and colour.
//
// Drawn with Shape instead of loading SVG files: no Qt SVG module to ship,
// and the colour follows the theme like text does. The paths are on Lucide's
// 24×24 grid; the layer with multisampling is what keeps the thin strokes
// smooth at small sizes.
import QtQuick
import QtQuick.Shapes
import "Icons.js" as Icons

Item {
    id: icon

    property string name: ""
    property color color: Theme.text
    property real size: 18
    // Lucide draws with 2; the design asks for a slightly finer line.
    property real strokeWidth: 1.75
    // Turns forever, for the waiting states (the "loader" icon).
    property bool spinning: false

    implicitWidth: size
    implicitHeight: size
    visible: name.length > 0

    readonly property bool painted: typeof softwareRendering !== "undefined" && softwareRendering
    // The Canvas smooths its own lines (and a software layer drops them).
    layer.enabled: !painted
    layer.samples: 4
    layer.smooth: true

    // Qt's software Shape renderer can crash when an icon in a popup that was
    // closed is shown again (Qt 6.4, its node reused); with software
    // rendering the same path is painted on a Canvas instead.
    Loader {
        anchors.fill: parent
        sourceComponent: icon.painted ? canvasIcon : shapeIcon
    }

    // The path is scaled, not the item: the curves are then flattened at the
    // final size, so a circle stays round at any size instead of showing the
    // segments of a 24-pixel drawing blown up.
    Component {
        id: shapeIcon
        Shape {
            id: drawing
            readonly property real factor: icon.width / 24

            ShapePath {
                scale: Qt.size(drawing.factor, drawing.factor)
                strokeColor: icon.color
                strokeWidth: icon.strokeWidth * drawing.factor
                fillColor: "transparent"
                capStyle: ShapePath.RoundCap
                joinStyle: ShapePath.RoundJoin
                PathSvg { path: Icons.paths[icon.name] || "" }
            }
        }
    }
    Component {
        id: canvasIcon
        Canvas {
            // A Path object: Context2D does not take the SVG text itself here.
            Path {
                id: outline
                PathSvg { path: Icons.paths[icon.name] || "" }
            }
            readonly property var look: [icon.name, icon.color, icon.strokeWidth, width, height]
            onLookChanged: requestPaint()
            onPaint: {
                var context = getContext("2d")
                context.reset()
                context.scale(width / 24, height / 24)
                context.strokeStyle = icon.color
                context.lineWidth = icon.strokeWidth
                context.lineCap = "round"
                context.lineJoin = "round"
                context.path = outline
                context.stroke()
            }
        }
    }

    RotationAnimator on rotation {
        running: icon.spinning && icon.visible
        from: 0
        to: 360
        duration: 900
        loops: Animation.Infinite
        onStopped: icon.rotation = 0
    }
    // The animator hands back the angle it got to once it has stopped, after
    // the line above: the icon that takes the spinner's place (a "+" after
    // "loader") is set upright again a moment later.
    onSpinningChanged: if (!spinning) upright.restart()
    Timer {
        id: upright
        interval: 120
        onTriggered: if (!icon.spinning) icon.rotation = 0
    }
}
