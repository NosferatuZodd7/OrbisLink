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
    property bool solid: false
    property string iconName: ""
    property real maximumWidth: Infinity

    readonly property bool jailbreak: tone === "brass"
    readonly property bool neutral: tone === "neutral" || jailbreak
    readonly property color toneColor: tone === "accent" || tone === "info" ? Theme.info
                                     : tone === "ok" ? Theme.ok
                                     : tone === "warn" ? Theme.warn
                                     : tone === "error" ? Theme.error
                                     : Theme.textSecondary
    readonly property color inkColor: neutral ? Theme.tagText
                                    : solid ? Theme.surfaceBase
                                    : tone === "accent" || tone === "info" ? Theme.infoText
                                    : tone === "ok" ? Theme.okText
                                    : tone === "warn" ? Theme.warnText
                                    : Theme.errorText
    readonly property string shownIcon: iconName.length > 0 ? iconName : jailbreak ? "unlock" : ""

    readonly property real iconPart: shownIcon.length > 0 ? 12 + (text.length > 0 ? Theme.space1 : 0) : 0
    implicitWidth: Math.min(maximumWidth, iconPart + Math.ceil(label.implicitWidth) + 2 * Theme.space2 + 2)
    implicitHeight: Theme.tagHeight
    radius: height / 2
    color: neutral ? Theme.tagFill
         : solid ? toneColor
         : tone === "accent" || tone === "info" ? Theme.infoFill
         : tone === "ok" ? Theme.okFill
         : tone === "warn" ? Theme.warnFill
         : Theme.errorFill
    border.width: neutral ? Theme.hairline : 0
    border.color: Theme.strokeSubtle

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
            color: tag.jailbreak ? Theme.henIcon : label.color
        }
        Text {
            id: label
            visible: tag.text.length > 0
            anchors.verticalCenter: parent.verticalCenter
            width: Math.min(implicitWidth, Math.max(0, tag.width - 2 * Theme.space2 - 2 - tag.iconPart))
            text: tag.text
            color: tag.inkColor
            font.family: tag.mono ? Theme.fontMono : Theme.fontSans
            font.pixelSize: Theme.typeCaption.pixelSize
            font.weight: Font.DemiBold
            elide: Text.ElideRight
        }
    }
}
