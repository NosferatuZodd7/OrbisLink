// SPDX-License-Identifier: AGPL-3.0-or-later
//
// A text field: a 36 px pill with an edge strong enough to find (at least
// 3:1), the accent edge while typing, and the focus ring when reached with
// the keyboard. `mono` for addresses, ports and IDs; `error` turns the edge
// to the error colour (the message goes under it, with an icon); `search`
// adds the search icon in front and a button that clears it.
import QtQuick
import QtQuick.Controls.Basic

TextField {
    id: field

    property bool mono: false
    property bool error: false
    property bool search: false

    color: Theme.textPrimary
    font: mono ? Theme.typeMono : Theme.typeBody
    selectByMouse: true
    placeholderTextColor: Theme.textTertiary
    implicitHeight: Theme.controlHeight
    leftPadding: search ? Theme.space4 + Theme.iconControl + Theme.space2 : Theme.space4
    rightPadding: search && text.length > 0 ? Theme.space1 + Theme.chipHeight + Theme.space1 : Theme.space4
    topPadding: 0
    bottomPadding: 0
    verticalAlignment: TextInput.AlignVCenter
    selectionColor: Theme.withAlpha(Theme.accent, 0.35)
    selectedTextColor: Theme.textPrimary
    Accessible.name: placeholderText

    readonly property bool keyboardFocus: activeFocus && (focusReason === Qt.TabFocusReason
                                                         || focusReason === Qt.BacktabFocusReason
                                                         || focusReason === Qt.ShortcutFocusReason)

    background: Rectangle {
        radius: height / 2
        color: "transparent"
        border.width: field.activeFocus || field.error ? 2 * Theme.hairline : Theme.hairline
        border.color: !field.enabled ? Theme.strokeSubtle
                    : field.error ? Theme.error
                    : field.activeFocus ? Theme.accent : Theme.strokeControl
        Behavior on border.color { ColorAnimation { duration: Theme.fast } }

        FocusRing {
            visible: field.keyboardFocus
        }
        Icon {
            visible: field.search
            x: Theme.space4
            anchors.verticalCenter: parent.verticalCenter
            name: "search"
            size: Theme.iconControl
            color: Theme.textSecondary
        }
    }

    StyledToolButton {
        visible: field.search && field.text.length > 0
        chip: true
        anchors.right: parent.right
        anchors.rightMargin: Theme.space1
        anchors.verticalCenter: parent.verticalCenter
        iconName: "close"
        focusPolicy: Qt.NoFocus
        ToolTip.text: qsTr("Clear")
        onClicked: field.clear()
    }
}
