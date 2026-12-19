// SPDX-License-Identifier: AGPL-3.0-or-later
//
// What every card on the games page's shelf has in common: a square picture
// on top (what goes in it is the card's) with soft corners, set in a thin
// frame of the raised surface, the name under it and a line of technical
// facts in mono. Under the mouse the frame takes the hover wash; picked out,
// the selection fill and edge. It keeps its size, so a row of cards stays in
// line. A card can also keep a quiet ring of its own (green: installed on
// the console).
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic
import QtQuick.Layouts

Item {
    id: tile

    property bool selected: false
    property bool dimmed: false
    // A lasting ring of the tile's own (green: installed on the console);
    // picking it shows the selection instead.
    property color glow: "transparent"
    readonly property bool glowing: glow.a > 0
    property int artSize: 148
    property string title: ""
    property string subtitle: ""
    // The line under the name is technical (a title ID, a version, a size):
    // set in mono. Off for words ("3 items", "Not available").
    property bool subtitleMono: true
    // The corner radius of the picture, which the cards' own art follows.
    readonly property int artRadius: Theme.radiusRow
    // The glass frame's width around the picture.
    readonly property int framePadding: Theme.space1
    // The square on top.
    default property alias content: holder.data

    // With the keys held (Shift picks a run of games while picking several).
    signal activated(int modifiers)

    readonly property bool hover: area.containsMouse
    // Where the pointer is over the tile, and where the last click was:
    // a card with a button of its own on the picture tells them apart.
    readonly property point pointer: Qt.point(area.mouseX, area.mouseY)
    property point clickPoint: Qt.point(-1, -1)

    width: artSize
    height: artSize + Theme.space3 + names.implicitHeight
    z: selected ? 2 : hover ? 1 : 0
    opacity: dimmed ? 0.55 : 1.0
    scale: area.pressed ? Theme.pressScale : 1.0
    Behavior on scale { NumberAnimation { duration: Theme.fast; easing.type: Easing.BezierSpline; easing.bezierCurve: Theme.ease } }

    Accessible.role: Accessible.Button
    Accessible.name: tile.title
    Accessible.description: tile.subtitle

    // The frame: the raised surface around the picture, the hover wash
    // under the mouse, the selection fill and edge when picked.
    Rectangle {
        id: frame
        anchors.fill: holder
        anchors.margins: -tile.framePadding
        radius: tile.artRadius + tile.framePadding
        color: tile.selected ? Theme.selectionFill
             : tile.hover ? Theme.over(Theme.hoverFill, Theme.surfaceRaised) : Theme.surfaceRaised
        border.width: tile.selected ? 2 * Theme.hairline : Theme.hairline
        border.color: tile.selected ? Theme.selectionEdge : Theme.strokeSubtle
        Behavior on color { ColorAnimation { duration: Theme.fast } }
        Behavior on border.color { ColorAnimation { duration: Theme.fast } }
    }

    Item {
        id: holder
        width: tile.artSize
        height: tile.artSize
    }

    // A lasting ring of the tile's own (green: installed on the console),
    // outside the frame.
    Rectangle {
        visible: tile.glowing && !tile.selected
        anchors.fill: frame
        anchors.margins: -Theme.focusGap - Theme.hairline
        radius: frame.radius + Theme.focusGap + Theme.hairline
        color: "transparent"
        border.width: 2 * Theme.hairline
        border.color: tile.glow
    }

    Column {
        id: names
        anchors.top: holder.bottom
        anchors.topMargin: Theme.space3
        width: tile.artSize
        spacing: Theme.space1
        Text {
            width: parent.width
            text: tile.title
            color: Theme.textPrimary
            font: Theme.typeBodyStrong
            wrapMode: Text.Wrap
            maximumLineCount: 2
            elide: Text.ElideRight
        }
        // Cut in the middle, whole in its tooltip.
        ElideText {
            visible: tile.subtitle.length > 0
            width: parent.width
            text: tile.subtitle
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
            tile.clickPoint = Qt.point(mouse.x, mouse.y)
            tile.activated(mouse.modifiers)
        }
    }

    // ── shared pieces of the games page, kept here because every file of
    // the page already depends on this one (and it on none of them). They
    // are the shared components under their old names: EmptyState is a
    // StateView, DialogHead a DialogHeader, DialogGlass the dialog sheet,
    // MenuGlass the overlay surface.

    // An empty state: the app's mark, a heading, one line of why, and the
    // way on (children). `kind` "error" shows the error look and `details`.
    component EmptyState: StateView {
        property string heading: ""
        property string line: ""
        title: heading
        text: line
    }

    // The head of a dialog: DialogHeader (group label, title, ‹ back, close).
    component DialogHead: DialogHeader {}

    // A fact about something, as a row of a ledger: the name on the left in
    // the secondary text, the value on the right (mono when it is technical),
    // a divider under it unless it is the last.
    component FactRow: Item {
        id: fact
        property string label: ""
        property string value: ""
        property bool mono: false
        property bool last: false
        implicitHeight: Theme.space8
        Text {
            id: factLabel
            anchors.left: parent.left
            anchors.verticalCenter: parent.verticalCenter
            text: fact.label
            color: Theme.textSecondary
            font: Theme.typeCaption
        }
        ElideText {
            anchors.right: parent.right
            anchors.left: factLabel.right
            anchors.leftMargin: Theme.space4
            anchors.verticalCenter: parent.verticalCenter
            horizontalAlignment: Text.AlignRight
            text: fact.value
            font: fact.mono ? Theme.typeMonoSmall : Theme.typeCaption
            elide: Text.ElideMiddle
        }
        EngravedRule {
            visible: !fact.last
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: parent.bottom
        }
    }

    // The sheet of a dialog (GlassDialog draws the same).
    component DialogGlass: Plate { level: "dialog" }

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
