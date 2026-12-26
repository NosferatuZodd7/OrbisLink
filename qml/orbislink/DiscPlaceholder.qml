// SPDX-License-Identifier: AGPL-3.0-or-later
//
// What a card shows when there is no picture: a disc lying under glass —
// a smoked face, a few fine rings of data, a light catching it across, a
// silver hub — a CD for a PS1 game, a DVD for a PS2 one, a Blu-ray for the
// rest, with what it is under it in mono capitals; a folder, a
// payload, an archive or a capture gets its own sign the same way. Never an empty card.
import QtQuick

Item {
    id: placeholder

    // "cd", "dvd", "bd", "folder", "payload", "archive", "image", "video"
    // (a capture not fetched yet) or "file".
    property string variant: "bd"
    // Written under it: "PS2", "PKG"…
    property string label: ""
    property real radius: Theme.radiusRow

    readonly property bool disc: variant === "cd" || variant === "dvd" || variant === "bd"
    // The theme's colours for it (Theme.artPalette): each disc a hint of its
    // own shade (a lavender-silver CD, a cyan-silver DVD, a blue Blu-ray), so
    // a shelf of them still reads as one.
    readonly property var art: Theme.artPalette
    readonly property color tint: variant === "cd" ? art.cd : variant === "dvd" ? art.dvd : art.bd
    readonly property real size: Math.min(width, height)

    // The glass the disc lies under: lighter at the top, a fine edge.
    Rectangle {
        anchors.fill: parent
        radius: placeholder.radius
        border.width: Theme.hairline
        border.color: Theme.strokeSubtle
        gradient: Gradient {
            GradientStop { position: 0.0; color: placeholder.art.glassTop }
            GradientStop { position: 1.0; color: placeholder.art.glassBottom }
        }
    }

    // The disc.
    Item {
        visible: placeholder.disc
        width: Math.round(placeholder.size * 0.60)
        height: width
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.verticalCenter: parent.verticalCenter
        anchors.verticalCenterOffset: placeholder.label.length > 0 ? -Math.round(placeholder.size * 0.07) : 0

        // A soft shadow under it, so it lies on the glass.
        Rectangle {
            anchors.centerIn: parent
            anchors.verticalCenterOffset: parent.width * 0.03
            width: parent.width * 1.02
            height: width
            radius: width / 2
            color: placeholder.art.shadow
        }
        // The face: the raised surface with a hint of the disc's tint.
        Rectangle {
            anchors.fill: parent
            radius: width / 2
            color: Theme.mix(Theme.surfaceRaised, placeholder.tint, placeholder.art.faceMix)
            border.width: Theme.hairline
            border.color: Theme.alpha(placeholder.tint, placeholder.art.edgeAlpha)
        }
        // The rings of data, fainter towards the hub.
        Repeater {
            model: [0.88, 0.76, 0.64, 0.52]
            Rectangle {
                required property real modelData
                required property int index
                anchors.centerIn: parent
                width: parent.width * modelData
                height: width
                radius: width / 2
                color: "transparent"
                border.width: Theme.hairline
                border.color: Theme.alpha(placeholder.tint, placeholder.art.ringAlpha - index * 0.05)
            }
        }
        // A light catching the surface: a soft band across, the way a disc
        // under glass throws back the room.
        Rectangle {
            anchors.centerIn: parent
            width: parent.width - 2
            height: width
            radius: width / 2
            rotation: -38
            gradient: Gradient {
                GradientStop { position: 0.0; color: "transparent" }
                GradientStop { position: 0.36; color: placeholder.art.glint }
                GradientStop { position: 0.50; color: "transparent" }
                GradientStop { position: 0.70; color: placeholder.art.glintSoft }
                GradientStop { position: 1.0; color: "transparent" }
            }
        }
        // The hub: a clear ring, the hole through it.
        Rectangle {
            anchors.centerIn: parent
            width: parent.width * 0.30
            height: width
            radius: width / 2
            color: placeholder.art.hub
            border.width: Theme.hairline
            border.color: placeholder.art.hubEdge
        }
        Rectangle {
            anchors.centerIn: parent
            width: parent.width * 0.11
            height: width
            radius: width / 2
            color: Theme.surfaceSunken
            border.width: Theme.hairline
            border.color: placeholder.art.holeEdge
        }
    }

    Icon {
        visible: !placeholder.disc
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.verticalCenter: parent.verticalCenter
        anchors.verticalCenterOffset: placeholder.label.length > 0 ? -Math.round(placeholder.size * 0.07) : 0
        name: placeholder.variant === "folder" ? "folder" : placeholder.variant === "payload" ? "zap"
            : placeholder.variant === "archive" ? "archive" : placeholder.variant === "image" ? "image"
            : placeholder.variant === "video" ? "play" : "file"
        // A folder inside a folder reads as a picture of its own.
        size: placeholder.size * (placeholder.variant === "folder" ? 0.48 : 0.34)
        color: placeholder.variant === "folder" ? Theme.textSecondary : Theme.textTertiary
    }

    Text {
        textFormat: Text.PlainText
        visible: placeholder.label.length > 0
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom
        anchors.bottomMargin: Math.round(placeholder.size * 0.08)
        text: placeholder.label
        color: placeholder.disc ? Theme.mix(placeholder.tint, Theme.textPrimary, placeholder.art.labelMix) : Theme.textSecondary
        font: Theme.typeMonoSmall
    }
}
