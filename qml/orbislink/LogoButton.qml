// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The emblem, as the way home: a click opens the consoles page (or, during
// a session, closes whatever page is over the picture).
//
// Quiet: under Motion Full a soft halo in the accent breathes once when it
// appears and once when the pointer comes over it, then rests; it gives a
// little when pressed. The picture is the logo as rendered in branding/logo.
import QtQuick
import QtQuick.Controls.Basic

Item {
    id: logo

    property real size: 40
    signal clicked()

    implicitWidth: size
    implicitHeight: size
    Accessible.role: Accessible.Button
    Accessible.name: qsTr("Home")
    Accessible.onPressAction: logo.clicked()
    activeFocusOnTab: true
    Keys.onReturnPressed: logo.clicked()
    Keys.onEnterPressed: logo.clicked()
    Keys.onSpacePressed: logo.clicked()

    // The halo: one breath, then still (and none under Reduced or Off).
    Rectangle {
        id: halo
        anchors.centerIn: orb
        width: Math.round(logo.size * 1.5)
        height: width
        radius: Theme.corner(width)
        color: Theme.accentSubtle
        opacity: 0
        SequentialAnimation {
            id: breathe
            running: logo.visible && Theme.loops
            NumberAnimation { target: halo; property: "opacity"; to: 1; duration: Theme.slow * 4 }
            NumberAnimation { target: halo; property: "opacity"; to: 0; duration: Theme.slow * 4 }
        }
    }

    Image {
        id: orb
        anchors.centerIn: parent
        width: logo.size
        height: logo.size
        source: "qrc:/icons/logo.png"
        sourceSize.width: logo.size * 2
        sourceSize.height: logo.size * 2
        smooth: true
        mipmap: true
        scale: mouse.pressed ? Theme.pressScale : 1.0
        Behavior on scale { NumberAnimation { duration: Theme.fast } }
    }

    MouseArea {
        id: mouse
        anchors.fill: parent
        hoverEnabled: true
        cursorShape: Qt.PointingHandCursor
        onEntered: if (Theme.loops) breathe.restart()
        onClicked: logo.clicked()
    }
    FocusRing {
        visible: logo.activeFocus
    }
    ToolTip.visible: mouse.containsMouse
    ToolTip.delay: Theme.tooltipDelay
    ToolTip.text: qsTr("Home")
}
