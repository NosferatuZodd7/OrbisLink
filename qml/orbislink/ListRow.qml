// SPDX-License-Identifier: AGPL-3.0-or-later
//
// A row of a list: 40 px, or 56 with a meta line. From the left: something
// leading (`leading`: a picture 32/40, an icon or a switch), the title (cut
// with a tooltip) over the meta line (mono when technical), a value on the
// right in mono, the row's main action (the children: one labelled chip
// button, always visible) and "⋯" for the rest. In a narrow row whose
// actions leave no room for the words they take a line under them. Under the
// mouse the hover
// wash; picked, the selection fill and a 3 px bar on the left; keyboard
// focus draws the ring inside the row. Enter or Space does the main thing
// (`activated`), Shift+F10 or the menu key opens the menu.
//
//   ListRow {
//       title: "Emulador de Exemplo"; meta: "Autor de Exemplo · v1.8.0"; metaMono: true
//       trailing: "22 MB"; hasMenu: true
//       leading: CoverArt { … }
//       StyledButton { chip: true; iconName: "download"; text: qsTr("Install") }
//       onMenuRequested: (from) => menu.popup(from)
//   }
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

FocusScope {
    id: row

    property string title: ""
    property string meta: ""
    property bool metaMono: false
    // The meta line's colour: a state's text tone (done, failed) where the
    // line says how something ended.
    property color metaColor: Theme.textSecondary
    // A file's name: in the mono, as on the console.
    property bool titleMono: false
    // The title's own name, for a self-test that reads it.
    property string titleObjectName: ""
    property string trailing: ""
    property bool selected: false
    property bool hasMenu: false
    // Off for a row that is only shown (a job): no hover wash, and a click
    // neither picks it nor gives it focus.
    property bool interactive: true
    property alias leading: leadingSlot.data
    default property alias actions: actionRow.data
    readonly property bool hovered: hover.hovered

    signal activated()
    signal menuRequested(Item from)

    readonly property int wordsHeight: meta.length > 0 ? Theme.rowHeightTwoLine : Theme.rowHeight
    readonly property bool stacked: width > 0 && actionRow.implicitWidth > 0
                                    && width - words.taken - actionRow.implicitWidth - words.spacing < Theme.space10 * 2
    implicitHeight: wordsHeight + (stacked ? actionRow.implicitHeight + Theme.space2 : 0)
    implicitWidth: Theme.listRowWidth
    activeFocusOnTab: true
    opacity: enabled ? 1 : Theme.disabledOpacity

    Accessible.role: Accessible.ListItem
    Accessible.name: meta.length > 0 ? title + ", " + meta : title
    Accessible.selected: selected

    Accessible.onPressAction: activated()
    Keys.onReturnPressed: activated()
    Keys.onEnterPressed: activated()
    Keys.onSpacePressed: activated()
    Keys.onMenuPressed: if (hasMenu) menuRequested(moreButton)
    Keys.onPressed: (event) => {
        if (hasMenu && event.key === Qt.Key_F10 && (event.modifiers & Qt.ShiftModifier)) {
            menuRequested(moreButton)
            event.accepted = true
        }
    }

    Rectangle {
        id: surface
        anchors.fill: parent
        radius: Theme.radiusRow
        color: row.selected ? Theme.selectionFill : row.hovered ? Theme.hoverFill : "transparent"
        Behavior on color { ColorAnimation { duration: Theme.fast } }

        // The selection bar.
        Rectangle {
            visible: row.selected
            x: 0
            y: Theme.space2
            width: Theme.markWidth
            height: parent.height - 2 * Theme.space2
            radius: Theme.corner(width)
            color: Theme.selectionEdge
        }
        // The keyboard's ring, inside the row so a list does not clip it.
        Rectangle {
            visible: row.activeFocus
            anchors.fill: parent
            radius: parent.radius
            color: "transparent"
            border.width: Theme.focusWidth
            border.color: Theme.focusRing
        }
    }

    HoverHandler { id: hover; enabled: row.interactive }
    TapHandler {
        enabled: row.interactive
        onTapped: {
            row.forceActiveFocus()
            row.activated()
        }
    }
    TapHandler {
        acceptedButtons: Qt.RightButton
        enabled: row.hasMenu
        onTapped: row.menuRequested(moreButton)
    }

    RowLayout {
        id: words
        // What stands beside the words and the actions.
        readonly property real taken: Theme.rowPadding + Theme.space2
                                      + (leadingSlot.visible ? leadingSlot.implicitWidth + spacing : 0)
                                      + (trailingText.visible ? trailingText.implicitWidth + spacing : 0)
                                      + (moreButton.visible ? moreButton.implicitWidth + spacing : 0)
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.leftMargin: Theme.rowPadding
        anchors.rightMargin: Theme.space2
        height: row.stacked ? row.wordsHeight : parent.height
        spacing: Theme.space3

        Item {
            id: leadingSlot
            Layout.alignment: Qt.AlignVCenter
            implicitWidth: childrenRect.width
            implicitHeight: childrenRect.height
            visible: children.length > 0
        }
        ColumnLayout {
            Layout.fillWidth: true
            Layout.alignment: Qt.AlignVCenter
            spacing: 0
            ElideText {
                objectName: row.titleObjectName
                Layout.fillWidth: true
                text: row.title
                // What a console says is shown as it is, never as markup.
                textFormat: Text.PlainText
                font: row.titleMono ? Theme.typeMono : Theme.typeBodyStrong
            }
            ElideText {
                Layout.fillWidth: true
                visible: row.meta.length > 0
                text: row.meta
                textFormat: Text.PlainText
                color: row.metaColor
                font: row.metaMono ? Theme.typeMonoSmall : Theme.typeCaption
            }
        }
        Text {
            id: trailingText
            textFormat: Text.PlainText
            Layout.alignment: Qt.AlignVCenter
            visible: row.trailing.length > 0
            text: row.trailing
            color: Theme.textSecondary
            font: Theme.typeMonoSmall
            horizontalAlignment: Text.AlignRight
        }
        Item {
            id: beside
            Layout.alignment: Qt.AlignVCenter
            visible: !row.stacked && actionRow.implicitWidth > 0
            implicitWidth: actionRow.implicitWidth
            implicitHeight: actionRow.implicitHeight
        }
        StyledToolButton {
            id: moreButton
            Layout.alignment: Qt.AlignVCenter
            visible: row.hasMenu
            chip: true
            iconName: "more-horizontal"
            focusPolicy: Qt.NoFocus
            Accessible.name: qsTr("More for %1").arg(row.title)
            ToolTip.visible: hovered
            ToolTip.text: qsTr("More")
            ToolTip.delay: Theme.tooltipDelay
            onClicked: row.menuRequested(moreButton)
        }
    }
    // Beside the words, where `beside` keeps its place, or under them.
    RowLayout {
        id: actionRow
        x: row.stacked ? Theme.rowPadding : words.x + beside.x
        y: row.stacked ? row.wordsHeight : words.y + beside.y
        width: Math.min(implicitWidth, row.width - Theme.rowPadding - Theme.space2)
        spacing: Theme.space2
    }
}
