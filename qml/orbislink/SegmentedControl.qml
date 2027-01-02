// SPDX-License-Identifier: AGPL-3.0-or-later
//
// A choice of one among a few, side by side: filters (All, Installed,
// Updates), a resolution, Motion. A sunken pill track; the chosen segment
// carries the selection fill and edge, which slide to the next choice.
// Segments are 28 px (`chip`, the default: in rows and headers) or 36.
// `slim`: the whole track as tall as a chip, for a row of chips.
//
// `model`: a list of strings, or of { text, icon, tip } (an icon alone needs
// a tip: it is the segment's name). `currentIndex` is the choice;
// `activated(index)` says the person chose. Arrow keys move the choice.
// `vertical` stacks the segments (the folded sidebar); `segmentWidth` gives
// icon-only segments one width to fill a row.
import QtQuick
import QtQuick.Controls.Basic

FocusScope {
    id: control

    property var model: []
    property int currentIndex: 0
    property bool chip: true
    property bool slim: false
    property bool vertical: false
    property real segmentWidth: 0
    // Names somebody gave: never in a theme's capitals. An entry of `model` may say otherwise for itself.
    property bool asIs: false
    // Where its colours come from: Theme, or Theme.stageLook on the stage.
    property var look: Theme
    signal activated(int index)
    readonly property bool solid: Theme.solidChoice
    readonly property color chosenText: solid ? look.onAccent : look.selectionText

    readonly property int inset: slim ? Theme.space1 / 2 : Theme.space1
    readonly property int segmentHeight: slim ? Theme.chipHeight - 2 * inset
                                       : chip ? Theme.chipHeight : Theme.controlHeight
    implicitWidth: Math.ceil(row.implicitWidth) + 2 * inset
    implicitHeight: (vertical ? row.implicitHeight : segmentHeight) + 2 * inset
    opacity: enabled ? 1 : Theme.disabledOpacity
    activeFocusOnTab: true
    Accessible.role: Accessible.PageTabList

    function entry(i) {
        var m = model[i]
        return typeof m === "string" ? { text: m, icon: "", tip: "", asIs: asIs }
                                     : { text: m.text || "", icon: m.icon || "", tip: m.tip || "",
                                         asIs: m.asIs === undefined ? asIs : m.asIs }
    }
    function choose(i) {
        if (i < 0 || i >= model.length || i === currentIndex)
            return
        currentIndex = i
        activated(i)
    }
    Keys.onLeftPressed: choose(currentIndex - 1)
    Keys.onRightPressed: choose(currentIndex + 1)
    Keys.onUpPressed: if (vertical) choose(currentIndex - 1)
    Keys.onDownPressed: if (vertical) choose(currentIndex + 1)

    Rectangle {
        anchors.fill: parent
        radius: Theme.corner(height)
        color: control.look.surfaceSunken
        border.width: Theme.hairline
        border.color: control.look.strokeSubtle
    }

    // The chosen segment's pill, sliding from one to the next.
    Rectangle {
        readonly property Item target: repeater.count > control.currentIndex && control.currentIndex >= 0
                                       ? repeater.itemAt(control.currentIndex) : null
        visible: target !== null
        x: row.x + (target ? target.x : 0)
        y: row.y + (target ? target.y : 0)
        width: target ? target.width : 0
        height: control.segmentHeight
        radius: Theme.corner(height)
        color: control.solid ? control.look.accent : control.look.selectionFill
        border.width: 2 * Theme.hairline
        border.color: control.look.selectionEdge
        Behavior on x { NumberAnimation { duration: Theme.normal; easing.type: Easing.BezierSpline; easing.bezierCurve: Theme.ease } }
        Behavior on y { NumberAnimation { duration: Theme.normal; easing.type: Easing.BezierSpline; easing.bezierCurve: Theme.ease } }
        Behavior on width { NumberAnimation { duration: Theme.normal; easing.type: Easing.BezierSpline; easing.bezierCurve: Theme.ease } }
    }

    FocusRing {
        visible: control.activeFocus
        border.color: control.look.focusRing
    }

    Grid {
        id: row
        x: control.inset
        y: control.inset
        columns: control.vertical ? 1 : Math.max(1, control.model.length)
        Repeater {
            id: repeater
            model: control.model.length
            delegate: Item {
                id: segment
                readonly property var info: control.entry(index)
                readonly property bool chosen: index === control.currentIndex
                implicitWidth: content.implicitWidth + 2 * Theme.space3
                width: info.text.length > 0 ? implicitWidth
                     : control.segmentWidth > 0 ? control.segmentWidth : control.segmentHeight
                height: control.segmentHeight
                Accessible.role: Accessible.PageTab
                Accessible.name: info.text.length > 0 ? info.text : info.tip
                Accessible.selected: chosen
                Accessible.onPressAction: control.choose(index)
                ToolTip.visible: hover.hovered && info.tip.length > 0
                ToolTip.text: info.tip
                ToolTip.delay: Theme.tooltipDelay

                Rectangle {
                    anchors.fill: parent
                    radius: Theme.corner(height)
                    color: control.look.hoverFill
                    visible: hover.hovered && !segment.chosen
                }
                Row {
                    id: content
                    x: Math.round((parent.width - width) / 2)
                    y: Math.round((parent.height - height) / 2)
                    spacing: Theme.space2
                    Icon {
                        visible: segment.info.icon.length > 0
                        anchors.verticalCenter: parent.verticalCenter
                        name: segment.info.icon
                        size: control.chip ? Theme.iconInline : Theme.iconControl
                        color: segment.chosen ? control.chosenText : control.look.textSecondary
                    }
                    Text {
                        textFormat: Text.PlainText
                        visible: segment.info.text.length > 0
                        anchors.verticalCenter: parent.verticalCenter
                        text: segment.info.text
                        color: segment.chosen ? control.chosenText : control.look.textPrimary
                        font: control.chip ? (segment.info.asIs ? Theme.typeChipAsIs : Theme.typeChip) : segment.info.asIs ? Theme.typeLabelAsIs : Theme.typeLabel
                    }
                }
                HoverHandler { id: hover; cursorShape: Qt.PointingHandCursor }
                TapHandler { onTapped: control.choose(index) }
            }
        }
    }
}
