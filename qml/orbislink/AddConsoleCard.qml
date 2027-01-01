// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The place next to the consoles for adding one more to the list: a card
// like theirs (Plate "raised", the same edge and height), a round button
// with a plus, "Add console" and one line under it. The whole card is the
// button, and it takes the keyboard focus.
import QtQuick

Item {
    id: card

    signal add()

    // The page sets the size, the same as a console card's.
    implicitWidth: 280
    implicitHeight: 240

    Accessible.role: Accessible.Button
    Accessible.name: qsTr("Add console")
    Accessible.description: qsTr("A PS4 or a PS5 on this network")
    Accessible.onPressAction: card.add()
    activeFocusOnTab: true
    Keys.onReturnPressed: card.add()
    Keys.onEnterPressed: card.add()
    Keys.onSpacePressed: card.add()

    // The same lift as the console cards (Motion Full only).
    transform: Translate {
        y: area.containsMouse && !area.pressed && Theme.motion === "full" ? -Theme.hoverLift : 0
        Behavior on y { NumberAnimation { duration: Theme.normal; easing.type: Easing.BezierSpline; easing.bezierCurve: Theme.ease } }
    }

    Plate {
        id: plate
        anchors.fill: parent
        hoverable: true
    }

    Column {
        anchors.verticalCenter: parent.verticalCenter
        x: Theme.cardPadding
        width: card.width - 2 * Theme.cardPadding
        spacing: Theme.space2

        // A round secondary button with the plus (drawn, not a control: the
        // card is the control).
        Rectangle {
            anchors.horizontalCenter: parent.horizontalCenter
            width: Theme.controlHeightLarge
            height: width
            radius: Theme.corner(width)
            color: Theme.buttonSecondaryFill
            border.width: Theme.hairline
            border.color: area.containsMouse ? Theme.selectionEdge : Theme.buttonSecondaryEdge
            Behavior on border.color { ColorAnimation { duration: Theme.fast } }
            Icon {
                anchors.centerIn: parent
                name: "plus"
                size: Theme.iconEmpty
                color: Theme.textPrimary
            }
        }
        Item { width: 1; height: Theme.space1 }
        Text {
            textFormat: Text.PlainText
            width: parent.width
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.WordWrap
            text: qsTr("Add console")
            color: Theme.textPrimary
            font: Theme.typeCardTitle
        }
        Text {
            textFormat: Text.PlainText
            width: parent.width
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.WordWrap
            text: qsTr("A PS4 or a PS5 on this network")
            color: Theme.textSecondary
            font: Theme.typeBody
        }
    }

    MouseArea {
        id: area
        anchors.fill: parent
        hoverEnabled: true
        cursorShape: Qt.PointingHandCursor
        onClicked: card.add()
    }
    FocusRing {
        radius: Theme.around(plate.radius, gap)
        visible: card.activeFocus
    }
}
