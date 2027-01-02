// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The top of every dialog (GlassDialog's header): an optional group label
// over the title (what kind of dialog this is, or whose: a game's name), the
// title in its own type (two lines at most, whole in
// a tooltip), an optional ‹ back before it
// and the close button in the top right corner; both buttons are centred on
// the title's first line. The dialog padding (24) on the left, a fixed gap
// under it. With a back button the title (and group label) starts after it,
// indented from the body's column: the ‹ sits in the padding's place.
import QtQuick
import QtQuick.Controls.Basic

Item {
    id: header

    property string title: ""
    // A group label over the title ("Console files", a game's name...);
    // without it the title stands alone.
    property string eyebrow: ""
    property bool eyebrowAsIs: false
    // The dialog the close button closes; without one there is no button.
    property var dialog: null
    property bool closable: dialog !== null
    // A ‹ before the title, back to where the dialog was opened from.
    property bool backable: false
    property string backText: qsTr("Back")
    signal back()
    readonly property alias closeButton: closeButton

    implicitHeight: Theme.dialogPadding + titleColumn.implicitHeight + Theme.space3

    StyledToolButton {
        id: backButton
        visible: header.backable
        x: Theme.space4
        y: titleColumn.y + titleText.y + Math.round((Theme.lineDialogTitle - height) / 2)
        iconName: "chevron-left"
        Accessible.name: header.backText
        ToolTip.visible: hovered
        ToolTip.text: header.backText
        ToolTip.delay: Theme.tooltipDelay
        onClicked: header.back()
    }

    Column {
        id: titleColumn
        x: backButton.visible ? backButton.x + backButton.width + Theme.space2 : Theme.dialogPadding
        y: Theme.dialogPadding
        width: parent.width - x - (closeButton.visible ? Theme.space4 + closeButton.width + Theme.space2
                                                       : Theme.dialogPadding)
        spacing: Theme.space1

        Eyebrow {
            width: parent.width
            visible: header.eyebrow.length > 0
            text: header.eyebrow
            asIs: header.eyebrowAsIs
            color: Theme.textSecondary
            elide: Text.ElideRight
        }
        Text {
            id: titleText
            width: parent.width
            text: header.title
            // Titles can carry a game's or a console's own name.
            textFormat: Text.PlainText
            color: Theme.textPrimary
            font: Theme.typeDialogTitle
            lineHeightMode: Text.FixedHeight
            lineHeight: Theme.lineDialogTitle
            wrapMode: Text.Wrap
            maximumLineCount: 2
            elide: Text.ElideRight
            Accessible.role: Accessible.Heading
            Accessible.name: text
            ToolTip.visible: titleHover.hovered && truncated
            ToolTip.text: text
            ToolTip.delay: Theme.tooltipDelay
            HoverHandler { id: titleHover }
        }
    }

    // The close button: the same corner of every dialog, eyebrow or not.
    StyledToolButton {
        id: closeButton
        visible: header.closable
        x: parent.width - width - Theme.space4
        // centred on the title's first line, as the back button, group label or not
        y: titleColumn.y + titleText.y + Math.round((Theme.lineDialogTitle - height) / 2)
        iconName: "close"
        Accessible.name: qsTr("Close")
        ToolTip.visible: hovered
        ToolTip.text: qsTr("Close")
        ToolTip.delay: Theme.tooltipDelay
        onClicked: header.dialog.close()
    }
}
