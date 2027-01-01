// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The application's button: a pill.
//
// Variants: primary (solid, one per screen at most), secondary (the
// default: a quiet fill with an edge), subtle (text only until the mouse
// comes; with `link`, in the accent, for a way on), danger (outline in the danger colour) and danger + solid (the one
// destructive action that must stand out). Sizes, one height each: `chip`
// 28 (inside a card or a list row), regular 36 (page header, dialog footer,
// toolbar, forms) and `large` 44 (the empty state's action, Play on the
// stage and on the card in use). An optional line icon sits before the text.
//
// The fit contract: a button is never wider than `maximumWidth` (set it, or
// Layout.maximumWidth, to the room its container has); a label that does
// not fit is cut with "…" and shown whole in a tooltip and in its accessible
// name. Rows of buttons in cards wrap (a Flow) instead of overflowing.
// Disabled: no fill, a hairline outline and the disabled text colour.
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

Button {
    id: button

    property bool primary: false
    property bool subtle: false
    // With subtle: the text in the accent, a link's look ("Change ›").
    property bool link: false
    property bool danger: false
    // With danger: solid, for the one destructive action that must stand out.
    property bool solid: false
    // One of a few, the one in use: as the chosen segment of the theme, where that is not a primary button's look.
    property bool chosen: false
    readonly property bool filled: chosen && enabled && Theme.accentLabels && !Theme.solidChoice
    property bool chip: false
    property bool large: false
    // A name somebody gave is in it: never in a theme's capitals.
    property bool asIs: false
    // Name of an icon from Icons.js, drawn before the text.
    property string iconName: ""
    // A picker: a chevron after the text says a menu opens.
    property bool opensMenu: false
    // An icon after the text: the menu's chevron, or "chevron-right" for a
    // way on to another view.
    property string trailingIcon: opensMenu ? "chevron-down" : ""
    // Requested width, as a minimum: in another language the same label may
    // be longer, and a button is never narrower than its text.
    property int minimumWidth: 0
    // The most the button may take; past it the label elides.
    property real maximumWidth: Infinity
    // Where a label too long is cut: the middle keeps a path's last folder.
    property int elide: Text.ElideRight
    // Where its colours come from: Theme, or Theme.stageLook on the stage.
    property var look: Theme

    readonly property int iconSize: chip ? Theme.iconInline : Theme.iconControl
    readonly property real iconSpace: (iconName.length > 0 ? iconSize + (text.length > 0 ? Theme.space2 : 0) : 0)
                                      + (trailingIcon.length > 0 ? iconSize + Theme.space2 : 0)
    readonly property real naturalWidth: text.length === 0 && iconName.length > 0
                                         ? implicitHeight
                                         : Math.max(minimumWidth, Math.ceil(keyLabel.implicitWidth) + iconSpace
                                                    + leftPadding + rightPadding)
    implicitWidth: Math.min(naturalWidth, maximumWidth)
    implicitHeight: chip ? Theme.chipHeight : large ? Theme.controlHeightLarge : Theme.controlHeight
    Layout.maximumWidth: maximumWidth
    // An icon alone is a circle; text keeps the pill's ends clear of it.
    readonly property int sidePadding: text.length === 0 ? 0 : chip ? Theme.space3 : large ? Theme.space6 : Theme.space4
    // A link that starts its line (first in its row, or wrapped in a Flow)
    // has its words on the line's edge, under the text above it. The same
    // width, so a Flow places it the same; its pill and what takes the click
    // reach space2 past the words, into the margin.
    readonly property bool flush: subtle && link && text.length > 0 && x <= 0
    leftPadding: flush ? 0 : sidePadding
    rightPadding: flush ? 2 * sidePadding : sidePadding
    leftInset: flush ? -Theme.space2 : 0
    rightInset: flush ? 2 * sidePadding - Theme.space2 : 0
    containmentMask: flush ? flushArea : null
    QtObject {
        id: flushArea
        function contains(point: point): bool {
            return point.x >= button.leftInset && point.x < button.width - button.rightInset
                && point.y >= 0 && point.y < button.height
        }
    }
    topPadding: 0
    bottomPadding: 0
    font: chip ? (asIs ? Theme.typeChipAsIs : Theme.typeChip) : asIs ? Theme.typeLabelAsIs : Theme.typeLabel

    scale: down ? Theme.pressScale : 1.0
    Behavior on scale { NumberAnimation { duration: Theme.fast; easing.type: Easing.BezierSpline; easing.bezierCurve: Theme.ease } }

    readonly property color fillColor: {
        if (!enabled)
            return "transparent"
        if (filled)
            return button.look.selectionFill
        if (primary || chosen)
            return down ? button.look.buttonPrimaryPressed : hovered ? button.look.buttonPrimaryHover : button.look.buttonPrimaryFill
        if (danger && solid)
            return button.look.buttonDangerSolidFill
        if (danger || subtle)
            return "transparent"
        return button.look.buttonSecondaryFill
    }
    // Where every button has an outline (Tactical) the small ones' is dim: the page's own actions come first.
    readonly property color edgeColor: !enabled ? (subtle && link ? "transparent" : Theme.marks ? button.look.divider : button.look.strokeSubtle)
                                     : filled ? button.look.selectionEdge
                                     : primary || chosen || solid || subtle ? "transparent"
                                     : danger ? (Theme.marks && chip ? Theme.alpha(button.look.buttonDangerEdge, 0.55) : button.look.buttonDangerEdge)
                                     : Theme.marks && chip ? button.look.strokeControl
                                     : button.look.buttonSecondaryEdge
    readonly property color textColor: !enabled ? button.look.textDisabled
                                     : filled ? button.look.selectionText
                                     : primary || chosen ? button.look.buttonPrimaryText
                                     : danger && solid ? button.look.buttonDangerSolidText
                                     : danger ? button.look.buttonDangerText
                                     : subtle && link ? button.look.accentText
                                     : subtle ? button.look.buttonSubtleText
                                     : button.look.buttonSecondaryText

    // Named for a screen reader even when it is an icon alone (from its tooltip).
    Accessible.role: opensMenu ? Accessible.ButtonMenu : Accessible.Button
    Accessible.name: text.length > 0 ? text : ToolTip.text
    Accessible.onPressAction: if (enabled) clicked()
    // The whole label when it is cut.
    ToolTip.visible: hovered && keyLabel.truncated
    ToolTip.text: text
    ToolTip.delay: Theme.tooltipDelay
    Component.onCompleted: {
        if (text.length === 0 && iconName.length > 0 && ToolTip.text.length === 0 && Accessible.name.length === 0)
            console.warn("StyledButton with the icon \"" + iconName + "\" alone has no name (Accessible.name or ToolTip.text)")
    }

    // The hand over anything that can be clicked.
    HoverHandler {
        cursorShape: button.enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
    }

    background: Rectangle {
        radius: Theme.corner(height)
        color: button.fillColor
        border.width: button.filled ? 2 * Theme.hairline : Theme.hairline
        border.color: button.edgeColor
        Behavior on color { ColorAnimation { duration: Theme.fast } }

        // Hover and press: a wash over the button's own fill (the primary
        // and the solid danger change their fill instead).
        Rectangle {
            anchors.fill: parent
            radius: Theme.corner(height)
            visible: button.enabled && !button.primary && !(button.chosen && !button.filled)
            color: button.down ? button.look.pressedFill : button.look.hoverFill
            opacity: button.down || button.hovered ? 1 : 0
            Behavior on opacity { NumberAnimation { duration: Theme.fast } }
        }

        FocusRing {
            visible: button.visualFocus
            border.color: button.look.focusRing
        }
    }

    contentItem: Item {
        Row {
            // Whole pixels: a centred row would otherwise sit on half a pixel.
            x: Math.round((parent.width - width) / 2)
            y: Math.round((parent.height - height) / 2)
            spacing: Theme.space2
            Icon {
                anchors.verticalCenter: parent.verticalCenter
                name: button.iconName
                size: button.iconSize
                color: button.textColor
                // The waiting icon turns on its own.
                spinning: button.iconName === "loader"
            }
            Text {
                id: keyLabel
                textFormat: Text.PlainText
                visible: text.length > 0
                anchors.verticalCenter: parent.verticalCenter
                width: Math.min(implicitWidth, Math.max(0, button.availableWidth - button.iconSpace))
                text: button.text
                font: button.font
                color: button.textColor
                elide: button.elide
                Behavior on color { ColorAnimation { duration: Theme.fast } }
            }
            Icon {
                visible: button.trailingIcon.length > 0
                anchors.verticalCenter: parent.verticalCenter
                name: button.trailingIcon
                size: button.iconSize
                color: button.textColor
            }
        }
    }
}
