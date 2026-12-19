// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The one dialog shell: the dialog sheet (Plate "dialog", its shadow) over
// the scrim, the header (DialogHeader: group label, title, close), the body
// inset by the dialog padding (24) on the sides and at the bottom, and a
// footer built with GlassDialog.Footer: a hairline, then a tertiary action on
// the left (`leading`) and the dialog's own buttons on the right, Cancel
// before the primary one. A footer that does not fit on one line stacks its
// buttons at the footer's full width (one width, one edge), by design:
// nothing overflows. A text-only button on the left keeps its label, not its
// pill, on the body's column.
//
// Widths: `size` "small" 440, "medium" 600 (default), "large" 840, "xl" 980,
// never wider than the window less 24 on each side. It opens with a fade and
// a slight scale under Motion Full, a fade under Reduced, at once under Off;
// it closes at once.
//
//   GlassDialog {
//       title: qsTr("Delete on the console?")
//       Text { … }   // or contentItem: …
//       footer: GlassDialog.Footer {
//           StyledButton { text: qsTr("Cancel"); onClicked: close() }
//           StyledButton { text: qsTr("Delete"); danger: true; solid: true }
//       }
//   }
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic
import QtQuick.Layouts

Dialog {
    id: dialog

    // A group label over the title.
    property string eyebrow: ""
    property string size: "medium"
    readonly property int sizeWidth: size === "small" ? Theme.dialogSmall
                                   : size === "large" ? Theme.dialogLarge
                                   : size === "xl" ? Theme.dialogXL
                                   : Theme.dialogMedium

    parent: Overlay.overlay
    // Placed by hand, rounded: centring an odd size lands on half pixels.
    x: parent ? Math.round((parent.width - width) / 2) : 0
    y: parent ? Math.round((parent.height - height) / 2) : 0
    width: Math.min(sizeWidth, parent ? parent.width - 2 * Theme.space6 : sizeWidth)
    modal: true
    padding: 0
    leftPadding: Theme.dialogPadding
    rightPadding: Theme.dialogPadding
    bottomPadding: Theme.dialogPadding

    Overlay.modal: Rectangle { color: Theme.scrim }
    background: Plate { level: "dialog" }
    header: DialogHeader {
        title: dialog.title
        eyebrow: dialog.eyebrow
        dialog: dialog
    }

    enter: Transition {
        NumberAnimation {
            property: "opacity"; from: 0; to: 1
            duration: Theme.slow; easing.type: Easing.BezierSpline; easing.bezierCurve: Theme.ease
        }
        NumberAnimation {
            property: "scale"; from: Theme.dialogScaleFrom; to: 1
            duration: Theme.slow; easing.type: Easing.BezierSpline; easing.bezierCurve: Theme.ease
        }
    }
    // It closes at once: what was under it is what the person goes back to.
    exit: null

    // The footer of every dialog. Children are the buttons on the right, in
    // reading order (Cancel, then the primary); `leading` holds a tertiary
    // action or a status line on the left, in the room the buttons leave.
    // Every button is clamped to the dialog's width.
    component Footer: Item {
        id: foot
        default property alias actions: actionGrid.data
        property alias leading: leadingRow.data
        property bool divider: true

        readonly property real room: width - 2 * Theme.dialogPadding
        // The width of the buttons on one line (a function read in a
        // binding: it follows every child's width and visibility).
        function lineWidth(items) {
            var sum = 0, n = 0
            for (var i = 0; i < items.length; ++i)
                if (items[i].visible) {
                    sum += items[i].implicitWidth
                    ++n
                }
            return sum + Math.max(0, n - 1) * Theme.space2
        }
        // Their height, one under the other or on one line (read from the
        // children: a GridLayout's own implicit height can lag a change of
        // its columns).
        function blockHeight(items, stack) {
            var sum = 0, most = 0, n = 0
            for (var i = 0; i < items.length; ++i)
                if (items[i].visible) {
                    sum += items[i].implicitHeight
                    most = Math.max(most, items[i].implicitHeight)
                    ++n
                }
            return stack ? sum + Math.max(0, n - 1) * Theme.space2 : most
        }
        readonly property real actionsWidth: lineWidth(actionGrid.children)
        readonly property real actionsHeight: blockHeight(actionGrid.children, stacked)
        readonly property real leadingWidth: lineWidth(leadingRow.children)
        // The leading part may be a status line that wraps: it needs only
        // part of its width beside the buttons.
        readonly property real leadingNeed: Math.min(leadingWidth, Theme.footerStatusMin)
        readonly property bool stacked: width > 0
            && leadingNeed + (leadingWidth > 0 ? Theme.space4 : 0) + actionsWidth > room

        readonly property real contentTop: Theme.hairline + Theme.space4
        // One line: as high as the taller of the two parts.
        readonly property real lineHeight: Math.max(actionsHeight, leadingRow.implicitHeight)
        implicitHeight: contentTop + Theme.space4
                        + (!stacked ? lineHeight
                           : (leadingWidth > 0 ? leadingRow.implicitHeight + Theme.space2 : 0) + actionsHeight)

        // A text-only button first on the left hangs its pill into the
        // padding, so its label starts on the body's column; its ends are
        // the tighter space2, so the pill keeps 16 px from the sheet's edge.
        readonly property real leadingHang: {
            for (var i = 0; i < leadingRow.children.length; ++i) {
                var item = leadingRow.children[i]
                if (item.visible)
                    return item.subtle === true && item.text.length > 0 ? item.leftPadding : 0
            }
            return 0
        }

        Component.onCompleted: {
            var all = [].concat(Array.from(actionGrid.children), Array.from(leadingRow.children))
            for (var i = 0; i < all.length; ++i)
                if ("maximumWidth" in all[i])
                    all[i].maximumWidth = Qt.binding(function () { return foot.room })
            for (var k = 0; k < leadingRow.children.length; ++k)
                if (leadingRow.children[k].subtle === true)
                    leadingRow.children[k].leftPadding = Qt.binding(function () { return Theme.space2 })
            // Stacked, every button takes the column's full width.
            for (var j = 0; j < actionGrid.children.length; ++j)
                actionGrid.children[j].Layout.fillWidth = Qt.binding(function () { return foot.stacked })
        }

        EngravedRule {
            visible: foot.divider
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
        }
        RowLayout {
            id: leadingRow
            x: Theme.dialogPadding - foot.leadingHang
            width: foot.leadingHang + (foot.stacked ? foot.room : Math.max(0, foot.room - foot.actionsWidth - Theme.space4))
            y: foot.contentTop + (foot.stacked ? 0 : Math.round((foot.lineHeight - implicitHeight) / 2))
            spacing: Theme.space2
        }
        GridLayout {
            id: actionGrid
            x: foot.width - Theme.dialogPadding - width
            width: foot.stacked ? foot.room : implicitWidth
            y: foot.stacked ? foot.contentTop + (foot.leadingWidth > 0 ? leadingRow.implicitHeight + Theme.space2 : 0)
                            : foot.contentTop + Math.round((foot.lineHeight - foot.actionsHeight) / 2)
            columns: foot.stacked ? 1 : Math.max(1, children.length)
            columnSpacing: Theme.space2
            rowSpacing: Theme.space2
        }
    }
}
