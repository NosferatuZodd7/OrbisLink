// SPDX-License-Identifier: AGPL-3.0-or-later
//
// A surface: the one shape the interface is built of. Its level says where
// it sits, back to front (Theme tokens):
// * "chrome"  — the sidebar and the toolbar band: translucent over the
//               backdrop, a hairline edge lit along the top.
// * "content" — the page pane and the docked transfers: the same, a little
//               more opaque. (The old "primary".)
// * "raised"  — what sits inside a pane: a card, a group of settings, a list.
//               Solid, so nothing translucent sits on something translucent.
//               The default (the old "subtle").
// * "sunken"  — a well one step below its pane: a log, a file list, a track.
//               (Also `sunken: true`.)
// * "overlay" — menus, tooltips, toasts, a floating pane: with a shadow.
//               (The old "secondary".)
// * "dialog"  — a dialog's sheet, with the deepest shadow.
// * "window"  — the one pane the application may sit in.
//
// * selected: what is chosen (the console in use): the selection fill and a
//   stronger edge. (`ornate` is its old name.)
// * glow: the soft glow under the console card in use.
// * hoverable: a wash under the mouse.
// * padding: the card padding its content keeps from the edge; children
//   anchor to `contentRect`-style margins of this much, never to the edge.
import QtQuick

Rectangle {
    id: plate

    property string level: "raised"
    property bool selected: false
    property bool ornate: false
    property bool sunken: false
    property bool glow: false
    property bool hoverable: false
    property int padding: Theme.cardPadding
    readonly property bool hovered: hoverable && hover.hovered

    // The old names of the levels still work.
    readonly property string kind: sunken ? "sunken"
                                 : level === "primary" ? "content"
                                 : level === "secondary" ? "overlay"
                                 : level === "subtle" ? "raised"
                                 : level
    readonly property bool chosen: selected || ornate
    readonly property bool floating: kind === "overlay" || kind === "dialog" || kind === "window"
    readonly property bool pane: kind === "chrome" || kind === "content" || kind === "window"

    radius: kind === "window" ? Theme.radiusWindow
          : kind === "chrome" || kind === "content" ? Theme.radiusPane
          : kind === "dialog" ? Theme.radiusDialog
          : Theme.radiusCard
    // The level's own fill (callers that change `color` for a while go back to it).
    readonly property color fill: chosen ? Theme.selectionFill
         : kind === "chrome" ? Theme.withAlpha(Theme.surfaceChrome, Theme.surfaceChromeOpacity)
         : kind === "content" ? Theme.withAlpha(Theme.surfaceContent, Theme.surfaceContentOpacity)
         : kind === "sunken" ? Theme.surfaceSunken
         : kind === "overlay" ? Theme.withAlpha(Theme.surfaceOverlay, Theme.surfaceOverlayOpacity)
         : kind === "dialog" ? Theme.withAlpha(Theme.surfaceDialog, Theme.surfaceDialogOpacity)
         : kind === "window" ? Theme.withAlpha(Theme.surfaceBase, Theme.surfaceBaseOpacity)
         : Theme.surfaceRaised
    color: fill
    border.width: chosen ? 2 * Theme.hairline : Theme.hairline
    border.color: chosen ? Theme.selectionEdge : Theme.strokeSubtle
    Behavior on color { ColorAnimation { duration: Theme.fast } }
    Behavior on border.color { ColorAnimation { duration: Theme.fast } }

    // The shadow (or the glow of the card in use), under the surface: a
    // 9-slice picture, the same under every renderer.
    BorderImage {
        readonly property var spec: Theme.shadowFor(plate.glow ? "inUse" : plate.kind)
        z: -1
        visible: plate.floating || plate.glow
        anchors.fill: parent
        anchors.margins: -spec.inset
        anchors.topMargin: -spec.inset + spec.y
        anchors.bottomMargin: -spec.inset - spec.y
        source: visible ? spec.source : ""
        border { left: spec.border; right: spec.border; top: spec.border; bottom: spec.border }
        opacity: spec.opacity
        smooth: true
    }

    // The lit top edge of the panes: the frame's upper part in the highlight.
    Item {
        visible: plate.pane && !plate.chosen
        anchors { left: parent.left; right: parent.right; top: parent.top }
        height: plate.radius
        clip: true
        Rectangle {
            width: parent.width
            height: plate.height
            radius: plate.radius
            color: "transparent"
            border.width: Theme.hairline
            border.color: Theme.strokeHighlight
        }
    }

    // The hover wash, over the surface's own fill.
    Rectangle {
        anchors.fill: parent
        radius: plate.radius
        color: Theme.hoverFill
        opacity: plate.hovered ? 1 : 0
        visible: opacity > 0
        Behavior on opacity { NumberAnimation { duration: Theme.fast } }
    }

    HoverHandler { id: hover; enabled: plate.hoverable }
}
