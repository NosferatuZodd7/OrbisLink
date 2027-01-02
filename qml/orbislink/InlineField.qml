// SPDX-License-Identifier: AGPL-3.0-or-later
//
// A text that can be edited where it is: it reads as plain text, shows a
// quiet wash under the pointer, and becomes a field with the accent edge
// when clicked, the way names are renamed in place; the focus ring when
// reached with the keyboard. 28 px, for rows and
// cards.
import QtQuick
import QtQuick.Controls.Basic

TextField {
    id: field

    property bool mono: false

    color: Theme.textPrimary
    font: mono ? Theme.typeMono : Theme.typeBody
    selectByMouse: true
    placeholderTextColor: Theme.textTertiary
    implicitHeight: Theme.chipHeight
    leftPadding: Theme.space2
    rightPadding: Theme.space2
    topPadding: 0
    bottomPadding: 0
    verticalAlignment: TextInput.AlignVCenter
    selectionColor: Theme.withAlpha(Theme.accent, 0.35)
    selectedTextColor: Theme.textPrimary

    readonly property bool keyboardFocus: activeFocus && (focusReason === Qt.TabFocusReason
                                                         || focusReason === Qt.BacktabFocusReason
                                                         || focusReason === Qt.ShortcutFocusReason)

    HoverHandler { id: hover; cursorShape: Qt.IBeamCursor }

    background: Rectangle {
        radius: Theme.radiusRow
        color: field.activeFocus ? "transparent" : hover.hovered ? Theme.hoverFill : "transparent"
        border.width: field.activeFocus ? 2 * Theme.hairline : 0
        border.color: Theme.accent
        Behavior on color { ColorAnimation { duration: Theme.fast } }

        FocusRing {
            radius: Theme.around(Theme.radiusRow, gap)
            visible: field.keyboardFocus
        }
    }

    Keys.onEscapePressed: field.focus = false
}
