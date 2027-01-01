// SPDX-License-Identifier: AGPL-3.0-or-later
//
// A tag, 24 px, round-ended: a version, a state, a kind, a count. Its tone
// says what kind of fact it is: "neutral", "accent", "info", "ok", "warn",
// "error", or "brass" for a jailbreak, which is drawn neutral with the open
// padlock in the jailbreak's colour (a jailbreak is not a state). A state
// tag carries its icon as well as its colour. `solid` for the one fact
// that matters on a card.
//
// The fit contract: never wider than `maximumWidth`; a text that does not
// fit is cut with "…" and shown whole in a tooltip.
import QtQuick
import QtQuick.Controls.Basic

Rectangle {
    id: tag

    property string text: ""
    property string tone: "neutral"
    property bool mono: false
    // A name somebody gave is in it: never in a theme's capitals.
    property bool asIs: false
    property bool solid: false
    property string iconName: ""
    property real maximumWidth: Infinity
    // Where its colours come from: Theme, or Theme.stageLook on the stage.
    property var look: Theme

    readonly property bool jailbreak: tone === "brass"
    readonly property bool neutral: tone === "neutral" || jailbreak
    // A count or a version in a theme's accent, where the accent names things; else in the colour of information.
    readonly property bool accented: tone === "accent" && Theme.accentLabels
    readonly property color toneColor: accented ? tag.look.accent
                                     : tone === "accent" || tone === "info" ? tag.look.info
                                     : tone === "ok" ? tag.look.ok
                                     : tone === "warn" ? tag.look.warn
                                     : tone === "error" ? tag.look.error
                                     : tag.look.textSecondary
    readonly property color inkColor: neutral ? tag.look.tagText
                                    : solid ? tag.look.surfaceBase
                                    : accented ? tag.look.accentText
                                    : tone === "accent" || tone === "info" ? tag.look.infoText
                                    : tone === "ok" ? tag.look.okText
                                    : tone === "warn" ? tag.look.warnText
                                    : tag.look.errorText
    readonly property string shownIcon: iconName.length > 0 ? iconName : jailbreak ? "unlock" : ""

    readonly property real iconPart: shownIcon.length > 0 ? 12 + (text.length > 0 ? Theme.space1 : 0) : 0
    implicitWidth: Math.min(maximumWidth, iconPart + Math.ceil(label.implicitWidth) + 2 * Theme.space2 + 2)
    implicitHeight: Theme.tagHeight
    radius: Theme.corner(height)
    color: neutral ? tag.look.tagFill
         : solid ? toneColor
         : accented ? tag.look.accentSubtle
         : tone === "accent" || tone === "info" ? tag.look.infoFill
         : tone === "ok" ? tag.look.okFill
         : tone === "warn" ? tag.look.warnFill
         : tag.look.errorFill
    // A frame is for what can be pressed: there a fact has none, and in Tactical a state has.
    border.width: (neutral ? !Theme.accentLabels : Theme.marks && !accented) ? Theme.hairline : 0
    border.color: neutral ? tag.look.strokeSubtle : toneColor

    Accessible.role: Accessible.StaticText
    Accessible.name: text
    ToolTip.visible: hover.hovered && label.truncated
    ToolTip.text: text
    ToolTip.delay: Theme.tooltipDelay
    HoverHandler { id: hover }

    Row {
        id: row
        x: Math.round((parent.width - width) / 2)
        y: Math.round((parent.height - height) / 2)
        spacing: Theme.space1
        Icon {
            id: glyph
            visible: tag.shownIcon.length > 0
            anchors.verticalCenter: parent.verticalCenter
            name: tag.shownIcon
            // Tags are 24 px with 12 px text: their icon is a step under iconInline.
            size: 12
            color: tag.jailbreak ? tag.look.henIcon : label.color
        }
        Text {
            id: label
            textFormat: Text.PlainText
            visible: tag.text.length > 0
            anchors.verticalCenter: parent.verticalCenter
            width: Math.min(implicitWidth, Math.max(0, tag.width - 2 * Theme.space2 - 2 - tag.iconPart))
            text: tag.text
            color: tag.inkColor
            font.family: tag.mono ? Theme.fontMono : Theme.fontSans
            font.pixelSize: Theme.typeCaption.pixelSize
            font.weight: Theme.typeChip.weight
            font.letterSpacing: tag.mono ? 0 : Theme.typeChip.letterSpacing
            font.capitalization: tag.mono || tag.asIs || tag.jailbreak ? Font.MixedCase : Theme.typeChip.capitalization
            elide: Text.ElideRight
        }
    }
}
