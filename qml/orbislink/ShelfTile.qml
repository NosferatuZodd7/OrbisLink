// SPDX-License-Identifier: AGPL-3.0-or-later
//
// What every tile on the games page's grid has in common: a 16:9 picture on
// top (what goes in it is the card's) with soft corners, then the name, a
// caption line (what it is, with a size or count on the right) and a line of
// technical facts in mono. At rest only the picture shows; under the mouse
// the whole tile takes the hover wash; picked out, the selection fill and
// edge (and the focus ring while the grid has the keys). It keeps its size
// whatever it holds, so a row of tiles shares its top, its picture and its
// name's baseline.
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic
import QtQuick.Layouts

Item {
    id: tile

    property bool selected: false
    // The focus ring around the selected tile (the grid has the keys).
    property bool focused: false
    property bool dimmed: false
    // The picture's width; the tile is this plus its padding on each side.
    property int artSize: Theme.gameTile
    property int artHeight: Math.round(artSize * 9 / 16)
    property string title: ""
    // The caption line: what it is ("Game · PS5", "3 items"), and on its
    // right a figure in mono (a size).
    property string meta: ""
    property string metaTrailing: ""
    // The mono line of technical facts (a title ID, a version).
    property string subtitle: ""
    // Off for words ("Waiting to convert").
    property bool subtitleMono: true
    // The corner radius of the picture, which the cards' own art follows.
    readonly property int artRadius: Theme.radiusRow
    // The tile's padding around the picture and the names.
    readonly property int framePadding: Theme.space2
    // The square on top.
    default property alias content: holder.data

    // With the keys held (Shift picks a run of games while picking several).
    signal activated(int modifiers)

    readonly property bool hover: area.containsMouse
    // Where the pointer is over the tile, and where the last click was:
    // a card with a button of its own on the picture tells them apart.
    // Both in the picture's coordinates.
    readonly property point pointer: Qt.point(area.mouseX - framePadding, area.mouseY - framePadding)
    property point clickPoint: Qt.point(-1, -1)

    width: artSize + 2 * framePadding
    height: framePadding + artHeight + Theme.space2 + Theme.gameTileNames + framePadding
    z: selected ? 2 : hover ? 1 : 0
    opacity: dimmed ? Theme.disabledOpacity : 1.0
    scale: area.pressed ? Theme.pressScale : 1.0
    Behavior on scale { NumberAnimation { duration: Theme.fast; easing.type: Easing.BezierSpline; easing.bezierCurve: Theme.ease } }

    Accessible.role: Accessible.Button
    Accessible.name: tile.title
    Accessible.onPressAction: tile.activated(0)
    Accessible.description: [tile.meta, tile.metaTrailing, tile.subtitle].filter(function (part) {
        return part.length > 0
    }).join(", ")

    // The tile: nothing at rest, the hover wash under the mouse, the
    // selection fill and edge when picked out.
    Rectangle {
        anchors.fill: parent
        radius: tile.artRadius + tile.framePadding
        color: tile.selected ? Theme.selectionFill : tile.hover ? Theme.hoverFill : "transparent"
        border.width: tile.selected ? 2 * Theme.hairline : 0
        border.color: Theme.selectionEdge
        Behavior on color { ColorAnimation { duration: Theme.fast } }
        FocusRing {
            visible: tile.selected && tile.focused
            radius: parent.radius + gap
        }
    }

    Item {
        id: holder
        x: tile.framePadding
        y: tile.framePadding
        width: tile.artSize
        height: tile.artHeight
    }

    // The names: one line each, cut with "…" and whole in a tooltip, so
    // every tile of a row keeps the same lines at the same heights.
    Column {
        id: names
        x: tile.framePadding
        y: holder.y + holder.height + Theme.space2
        width: tile.artSize
        height: Theme.gameTileNames
        spacing: Theme.space1
        ElideText {
            width: parent.width
            text: tile.title
            textFormat: Text.PlainText
            color: Theme.textPrimary
            font: Theme.typeBodyStrong
        }
        // Empty lines fold up: the lines a tile has come right under its name.
        Item {
            visible: tile.meta.length > 0 || tile.metaTrailing.length > 0
            width: parent.width
            height: Theme.lineCaption
            ElideText {
                id: metaText
                anchors.left: parent.left
                anchors.right: trailing.left
                anchors.rightMargin: trailing.text.length > 0 ? Theme.space2 : 0
                text: tile.meta
                textFormat: Text.PlainText
                color: Theme.textSecondary
                font: Theme.typeCaption
            }
            Text {
                id: trailing
                anchors.right: parent.right
                anchors.baseline: metaText.baseline
                text: tile.metaTrailing
                textFormat: Text.PlainText
                color: Theme.textSecondary
                font: Theme.typeMonoSmall
            }
        }
        // Cut in the middle, whole in its tooltip.
        ElideText {
            visible: tile.subtitle.length > 0
            width: parent.width
            text: tile.subtitle
            textFormat: Text.PlainText
            color: Theme.textSecondary
            font: tile.subtitleMono ? Theme.typeMonoSmall : Theme.typeCaption
            elide: Text.ElideMiddle
        }
    }

    MouseArea {
        id: area
        anchors.fill: parent
        hoverEnabled: true
        cursorShape: Qt.PointingHandCursor
        onClicked: (mouse) => {
            tile.clickPoint = Qt.point(mouse.x - tile.framePadding, mouse.y - tile.framePadding)
            tile.activated(mouse.modifiers)
        }
    }

    // ── shared pieces of the games page, kept here because every file of
    // the page already depends on this one (and it on none of them).
    // MenuGlass is the overlay surface.

    // A fact about something, as a row of a ledger: the name in its column
    // in the secondary text, the value beside it (mono when it is
    // technical, then one line cut in the middle and whole in its tooltip;
    // words go on to a second line). Names and values of a ledger share their two columns.
    component FactRow: Item {
        id: fact
        property string label: ""
        property string value: ""
        property bool mono: false
        property int labelWidth: Theme.factLabelWidth
        implicitHeight: Math.max(Theme.space6, factValue.y + factValue.height + factLabel.y)
        ElideText {
            id: factLabel
            y: Math.round((Theme.space6 - height) / 2)
            width: fact.labelWidth
            text: fact.label
            textFormat: Text.PlainText
            color: Theme.textSecondary
            font: Theme.typeBody
        }
        ElideText {
            id: factValue
            anchors.left: factLabel.right
            anchors.leftMargin: Theme.space3
            anchors.right: parent.right
            anchors.baseline: factLabel.baseline
            // A count stays with what it counts ("1 add-on") over two lines.
            text: fact.mono ? fact.value : fact.value.replace(/(\d) /g, "$1\u00a0")
            textFormat: Text.PlainText
            font: fact.mono ? Theme.typeMono : Theme.typeBody
            wrapMode: fact.mono ? Text.NoWrap : Text.WordWrap
            maximumLineCount: fact.mono ? 1 : 2
            elide: fact.mono ? Text.ElideMiddle : Text.ElideRight
        }
    }

    // The surface of a menu: the overlay level, with its shadow.
    component MenuGlass: Plate {
        level: "overlay"
        radius: Theme.radiusRow + Theme.space1
    }

    // Under a row of tabs: the hairline the chosen tab's accent mark sits
    // on (StyledTab draws the mark). Filters use SegmentedControl instead.
    component TabTrack: Item {
        Rectangle {
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            height: Theme.hairline
            color: Theme.divider
        }
    }

    // Several picked at once: what to do with all of them, on a pill of the
    // overlay surface floating at the foot of the grid (as the toast). The
    // words on the left, the actions (children, chips) on the right; when
    // they do not fit beside the words they go on a line of their own under
    // them, and the pill takes a card's corners. A hint is never cut.
    component SelectionBar: Plate {
        id: bar
        property string text: ""
        // The words as a hint (nothing picked yet), or as the count.
        property bool hint: false
        default property alias actions: barActions.data
        readonly property real room: (parent ? parent.width : 0) - 2 * Theme.space4
        readonly property real actionsWidth: {
            var sum = 0, n = 0
            for (var i = 0; i < barActions.children.length; ++i)
                if (barActions.children[i].visible) {
                    sum += barActions.children[i].implicitWidth
                    ++n
                }
            return sum + Math.max(0, n - 1) * Theme.space2
        }
        // A hint that does not fit in one line beside the actions takes two.
        readonly property real textWidth: Math.ceil(barText.implicitWidth * (hint && Theme.space4 + barText.implicitWidth
                                              + Theme.space3 + actionsWidth + Theme.space2 > room ? 0.6 : 1))
        readonly property real textNeed: hint ? textWidth : Math.min(textWidth, Theme.footerStatusMin)
        readonly property bool stacked: Theme.space4 + textNeed + Theme.space3 + actionsWidth + Theme.space2 > room
        level: "overlay"
        // Centred over its parent on whole pixels (an anchor would leave a half).
        x: Math.round(((parent ? parent.width : 0) - width) / 2)
        radius: stacked ? Theme.radiusCard : height / 2
        // Whole pixels up: rounding down would cut the words' last letter.
        width: Math.min(Math.floor(room), Theme.space4 + textWidth + Theme.space3 + Math.ceil(actionsWidth) + Theme.space2)
        height: stacked ? Theme.space3 + barText.height + Theme.space2 + barActions.height + Theme.space3
                        : Theme.chipHeight + 2 * Theme.space2
        Accessible.role: Accessible.ToolBar
        Accessible.name: text
        // No button wider than the pill.
        Component.onCompleted: {
            for (var i = 0; i < barActions.children.length; ++i)
                if ("maximumWidth" in barActions.children[i])
                    barActions.children[i].maximumWidth = Qt.binding(function () { return bar.room - 2 * Theme.space4 })
        }
        ElideText {
            id: barText
            x: Theme.space4
            y: bar.stacked ? Theme.space3 : Math.round((bar.height - height) / 2)
            width: bar.stacked ? bar.width - 2 * Theme.space4
                               : bar.width - Theme.space4 - Theme.space3 - bar.actionsWidth - Theme.space2
            text: bar.text
            textFormat: Text.PlainText
            color: bar.hint ? Theme.textSecondary : Theme.textPrimary
            font: bar.hint ? Theme.typeBody : Theme.typeBodyStrong
            wrapMode: bar.hint ? Text.WordWrap : Text.NoWrap
            maximumLineCount: bar.hint ? 2 : 1
        }
        Flow {
            id: barActions
            x: bar.stacked ? Theme.space4 : bar.width - Theme.space2 - width
            y: bar.stacked ? barText.y + barText.height + Theme.space2 : Theme.space2
            width: bar.stacked ? bar.width - 2 * Theme.space4 : bar.actionsWidth
            spacing: Theme.space2
        }
    }

    // A tag on a cover: on a solid chip of the overlay surface, so it reads
    // over any picture.
    component CoverTag: Rectangle {
        property alias text: coverTagInner.text
        property alias tone: coverTagInner.tone
        property alias mono: coverTagInner.mono
        property alias iconName: coverTagInner.iconName
        property alias maximumWidth: coverTagInner.maximumWidth
        implicitWidth: coverTagInner.implicitWidth
        implicitHeight: coverTagInner.implicitHeight
        radius: height / 2
        color: Theme.surfaceOverlay
        Tag {
            id: coverTagInner
            anchors.fill: parent
        }
    }
}
