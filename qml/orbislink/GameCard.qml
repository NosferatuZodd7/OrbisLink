// SPDX-License-Identifier: AGPL-3.0-or-later
//
// A PS1 or PS2 disc found on the PC, as a card of the same size and shape
// as the library's (ShelfTile, Theme.gameTile), written as the library
// writes a disc: its cover on top (a disc until it is found), then the name,
// the platform with the size, and the serial in mono. The round mark in the
// cover's corner picks it, to do several at once; a click anywhere else
// opens it. While it is on its way to the console, the step's loader sits
// over the cover, a ProgressTrack fills along its foot, and the mono line
// says where it is.
import QtQuick
import QtQuick.Controls.Basic

ShelfTile {
    id: card

    property var game: ({})
    // Picked, to do several at once.
    property bool checked: false
    // Where it is on its way to the console (games.progress), or null.
    property var progress: null
    readonly property string stage: progress ? progress.stage : ""
    readonly property bool busy: stage === "waiting" || stage === "converting"
                                 || stage === "sending" || stage === "installing"
    readonly property bool ps2: game.platform === "ps2"
    // The game's cover, from the collection by its serial (shelf.cover).
    readonly property string cover: shelf.coverRevision >= 0 ? shelf.cover(game.platform || "", game.serial || "") : ""

    signal open()
    signal toggle()

    Accessible.checkable: true
    Accessible.checked: checked
    Accessible.description: [sendOnly.visible ? sendOnly.text : "", meta, metaTrailing, subtitle].filter(function (part) {
        return part.length > 0
    }).join(", ")

    artSize: Theme.gameTile
    title: (game.title || "") + (game.disc > 0 ? qsTr(" (disc %1)").arg(game.disc) : "")
    // As the library writes a disc: the platform, its size, then the serial
    // in mono; on its way, the step under way in words in the serial's place.
    meta: ps2 ? "PS2" : "PS1"
    metaTrailing: game.sizeText || ""
    subtitle: stage.length > 0 ? stageText : (game.serial || "")
    subtitleMono: stage.length === 0
    // The tile's own click (ShelfTile's) covers the cover: on the round mark,
    // or with Ctrl or Shift held, it picks; anywhere else it opens.
    function onBox(point) {
        return point.x >= box.x - Theme.space1 && point.x <= box.x + box.width + Theme.space1
            && point.y >= box.y - Theme.space1 && point.y <= box.y + box.height + Theme.space1
    }
    readonly property bool overBox: hover && onBox(pointer)
    onActivated: (modifiers) => {
        if (onBox(clickPoint) || (modifiers & (Qt.ControlModifier | Qt.ShiftModifier)))
            card.toggle()
        else
            card.open()
    }

    // What the step under way is, in a few words.
    readonly property string stageText: {
        var p = card.progress
        if (!p) return ""
        var pct = Math.floor(p.percent || 0) + "%"
        switch (p.stage) {
        case "waiting": return qsTr("Waiting to convert")
        case "converting":
            if (p.step === "download") return qsTr("Emulator files · %1").arg(pct)
            if (p.step === "unpack") return qsTr("Unpacking · %1").arg(pct)
            if (p.step === "cover") return qsTr("Getting the cover")
            return qsTr("Converting · %1").arg(pct)
        case "converted": return qsTr("Package ready")
        case "sending": return p.waiting ? qsTr("Waiting to send") : qsTr("Sending · %1").arg(pct)
        case "sent": return qsTr("On the console")
        case "installing": return p.waiting ? qsTr("Waiting to install") : qsTr("Installing · %1").arg(pct)
        case "installed": return qsTr("Installed")
        }
        return p.message ? p.message : qsTr("Failed")
    }

    CoverArt {
        anchors.fill: parent
        crop: true
        picture: card.cover
        radius: card.artRadius
        placeholder: card.ps2 ? "dvd" : "cd"
        // The platform is in the caption under it.
        label: ""
    }

    // Picked: the selection's edge around the cover, as in the library.
    Rectangle {
        anchors.fill: parent
        visible: card.checked
        radius: card.artRadius
        color: "transparent"
        border.width: 2 * Theme.hairline
        border.color: Theme.selectionEdge
    }

    // On its way: the cover under the theme's overlay surface, the step's
    // loader over it, and the progress track along its foot in the step's
    // colour.
    Rectangle {
        anchors.fill: parent
        visible: card.stage.length > 0
        radius: card.artRadius
        color: Theme.coverVeil
        StageLoader {
            id: stageLoader
            anchors.centerIn: parent
            // Over and done (the package made, sent, installed): green.
            stage: card.stage === "converted" || card.stage === "sent" ? "done" : card.stage
            percent: card.progress ? card.progress.percent || 0 : 0
            waiting: card.progress ? card.progress.waiting === true : false
        }
        ProgressTrack {
            visible: card.busy
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            anchors.margins: Theme.space2
            // Standing by: the whole track, faint.
            value: stageLoader.standing ? 1 : (card.progress ? card.progress.percent || 0 : 0) / 100
            fill: stageLoader.standing ? Theme.alpha(stageLoader.tone, Theme.standbyAlpha) : stageLoader.tone
        }
    }

    // No emulator for it yet, or not a game: said on the cover's top, as the
    // library's tags are, the why in its tooltip.
    ShelfTile.CoverTag {
        id: sendOnly
        visible: !card.game.convertible && card.stage.length === 0
        anchors.left: parent.left
        anchors.top: parent.top
        anchors.margins: Theme.space2
        maximumWidth: parent.width - 3 * Theme.space2 - box.width
        text: (card.game.bootFile || "").length > 0 ? qsTr("Not a game") : qsTr("No emulator")
        tone: "warn"
        iconName: "warning"
        HoverHandler { id: warnHover }
        ToolTip.visible: warnHover.hovered
        ToolTip.delay: Theme.tooltipDelay
        ToolTip.text: (card.game.bootFile || "").length > 0
                      ? qsTr("This disc starts %1, not a game: a disc of software or a tool (PS2 Linux, a demo "
                             + "disc…). There is no game in it to convert.").arg(card.game.bootFile)
                      : (card.game.problem || "").length > 0 ? card.game.problem
                      : qsTr("No emulator for this game yet: it can be sent as it is, not converted")
    }

    // The round mark that picks it, under the mouse or once picked, as in the
    // library.
    Rectangle {
        id: box
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.margins: Theme.space2
        width: Theme.tagHeight
        height: Theme.tagHeight
        radius: height / 2
        visible: card.checked || card.hover
        color: card.checked ? Theme.buttonPrimaryFill : card.overBox ? Theme.over(Theme.hoverFill, Theme.surfaceOverlay)
                                                                  : Theme.surfaceOverlay
        border.width: card.checked ? 0 : 2 * Theme.hairline
        border.color: Theme.strokeControl
        Icon {
            anchors.centerIn: parent
            visible: card.checked
            name: "check"
            size: Theme.iconInline
            color: Theme.buttonPrimaryText
        }
        ToolTip.visible: card.overBox
        ToolTip.delay: Theme.tooltipDelay
        ToolTip.text: card.checked ? qsTr("Leave out") : qsTr("Pick, to do several at once")
    }
}
