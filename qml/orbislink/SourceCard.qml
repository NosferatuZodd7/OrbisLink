// SPDX-License-Identifier: AGPL-3.0-or-later
//
// A place on the shelf's home: the console's library, a drive, a folder of
// this PC. A card of the row: the cover of the first game in it (or the
// sign of what it is), its name, its path in mono and how many things it
// holds, and a chevron: a click opens it. A star marks a favourite; a place
// that is not there now (a drive taken out) is shown faded and says so.
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic

Item {
    id: card

    property var info: ({})
    property bool selected: false
    // The focus ring around the selected card (the grid has the keys).
    property bool focused: false
    readonly property var previews: info.previews || []
    // A real cover only: a game without one would show a stand-in disc.
    readonly property bool hasCover: previews.length > 0 && (previews[0].picture || "").length > 0
    readonly property int count: info.count === undefined ? -1 : info.count
    readonly property bool available: info.available !== false
    readonly property bool hover: area.containsMouse

    readonly property string sign: info.kind === "console" ? "gamepad"
                                 : info.kind === "usb" ? "usb"
                                 : info.kind === "drive" ? "hard-drive"
                                 : info.kind === "pc" ? "laptop" : "folder"
    readonly property string countText: !available ? qsTr("Not available")
                                      : count < 0 ? qsTr("Reading…") : qsTr("%n item(s)", "", count)

    signal activated(int modifiers)

    implicitHeight: Theme.placeCardHeight
    opacity: available ? 1 : Theme.disabledOpacity
    scale: area.pressed ? Theme.pressScale : 1.0
    Behavior on scale { NumberAnimation { duration: Theme.fast; easing.type: Easing.BezierSpline; easing.bezierCurve: Theme.ease } }

    Accessible.role: Accessible.Button
    Accessible.name: info.title || ""
    Accessible.onPressAction: card.activated(0)
    Accessible.description: [info.path || "", countText, info.favorite === true ? qsTr("Favourite") : ""]
                            .filter(function (part) { return part.length > 0 }).join(", ")

    Plate {
        anchors.fill: parent
        selected: card.selected
        hoverable: true
        FocusRing {
            visible: card.selected && card.focused
            radius: Theme.around(parent.radius, gap)
        }
    }

    // The first cover, or the sign of the place on the sunken surface.
    Rectangle {
        id: art
        x: Theme.cardPadding
        anchors.verticalCenter: parent.verticalCenter
        width: Theme.gameArt - Theme.space2
        height: width
        radius: Theme.radiusRow
        color: Theme.surfaceSunken
        border.width: Theme.hairline
        border.color: Theme.strokeSubtle
        CoverArt {
            anchors.fill: parent
            visible: card.hasCover
            crop: true
            radius: parent.radius
            picture: visible ? card.previews[0].picture : ""
            placeholder: visible ? (card.previews[0].placeholder || "bd") : "bd"
        }
        Icon {
            visible: !card.hasCover
            anchors.centerIn: parent
            name: card.sign
            size: Theme.iconEmpty
            color: Theme.textSecondary
        }
    }

    Column {
        anchors.left: art.right
        anchors.leftMargin: Theme.space3
        anchors.right: marks.left
        anchors.rightMargin: Theme.space2
        anchors.verticalCenter: parent.verticalCenter
        ElideText {
            width: parent.width
            text: card.info.title || ""
            textFormat: Text.PlainText
            color: Theme.textPrimary
            font: Theme.typeBodyStrong
        }
        ElideText {
            visible: (card.info.path || "").length > 0
            width: parent.width
            text: card.info.path || ""
            textFormat: Text.PlainText
            color: Theme.textSecondary
            font: Theme.typeMonoSmall
            elide: Text.ElideMiddle
        }
        ElideText {
            width: parent.width
            text: card.countText
            textFormat: Text.PlainText
            color: Theme.textSecondary
            font: Theme.typeCaption
        }
    }

    // A favourite's star, and the way in.
    Row {
        id: marks
        anchors.right: parent.right
        anchors.rightMargin: Theme.cardPadding
        anchors.verticalCenter: parent.verticalCenter
        spacing: Theme.space2
        Icon {
            visible: card.info.favorite === true
            name: "star"
            size: Theme.iconControl
            color: Theme.textSecondary
        }
        Icon {
            name: "chevron-right"
            size: Theme.iconControl
            color: Theme.textSecondary
        }
    }

    MouseArea {
        id: area
        anchors.fill: parent
        hoverEnabled: true
        cursorShape: Qt.PointingHandCursor
        onClicked: (mouse) => card.activated(mouse.modifiers)
    }
}
