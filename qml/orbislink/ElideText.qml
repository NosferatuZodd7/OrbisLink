// SPDX-License-Identifier: AGPL-3.0-or-later
//
// One line of text that may be too long for its place (a console's, a
// game's, a file's name): cut with "…", shown whole in a tooltip under the
// pointer and always whole to a screen reader.
import QtQuick
import QtQuick.Controls.Basic

Text {
    id: line
    textFormat: Text.PlainText
    elide: Text.ElideRight
    maximumLineCount: 1
    color: Theme.textPrimary
    font: Theme.typeBody
    Accessible.role: Accessible.StaticText
    Accessible.name: text
    ToolTip.visible: hover.hovered && truncated
    ToolTip.text: text
    ToolTip.delay: Theme.tooltipDelay
    HoverHandler { id: hover }
}
