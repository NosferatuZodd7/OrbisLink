// SPDX-License-Identifier: AGPL-3.0-or-later
//
// A game, an app or a file on the shelf: its cover (or a disc), its name,
// what it is and its size, and the facts that tell copies apart (title ID,
// version) in mono. On the cover, a tag says what is worth knowing at a
// glance: an update or add-on on this PC the console does not have, a
// package of this PC already installed, parts, an archive. While several are
// being picked, a round mark in the cover's corner says whether this one is.
import QtQuick

ShelfTile {
    id: card

    property var info: ({})
    // Picking several: whether it can be picked, and whether it is.
    property bool picking: false
    property bool checked: false

    title: info.title || info.name || ""
    // The kind, then the platform unless the kind says it already.
    readonly property string platformText: (info.platform || "").toUpperCase()
    meta: [kindTag, platformText === kindTag ? "" : platformText].filter(function (part) {
        return part.length > 0
    }).join(" · ")
    metaTrailing: info.sizeText || ""
    // A game with its packages in it: what comes with it, in words.
    readonly property var pieces: info.kind === "game" ? info.pieces || [] : []
    function countOf(kind) { return pieces.filter(function (p) { return p.kind === kind && p.ids.length > 0 }).length }
    subtitleMono: pieces.length === 0
    subtitle: pieces.length > 0
              ? [countOf("update") > 0 ? qsTr("%n update(s)", "", countOf("update")) : "",
                 countOf("addon") > 0 ? qsTr("%1 DLC").arg(countOf("addon")) : ""].filter(function (part) {
                    return part.length > 0
                }).join(" · ") || qsTr("Only the game")
              : [info.titleId || "", info.version ? "v" + info.version : ""].filter(function (part) {
        return part.length > 0
    }).join(" · ") || (info.titleId ? "" : (info.name || ""))
    dimmed: info.readable === false

    // "PKG", "ISO", "APP"…: what the file is, for the placeholder's label.
    readonly property string typeText: info.app ? "APP"
                                     : info.ext ? info.ext.substring(1).toUpperCase() : ""
    // What it is, in a word.
    readonly property string kindTag: {
        if (info.app) return qsTr("App")
        switch (info.kind) {
        case "game": return qsTr("Game")
        case "installed":
        case "package":
            return info.category === "gp" || info.category === "gpd" ? qsTr("Patch")
                 : info.category === "ac" ? qsTr("DLC")
                 : info.category === "gdt" ? qsTr("Theme")
                 : qsTr("Game")
        case "disc": return info.platform ? info.platform.toUpperCase() : typeText
        case "image": return qsTr("Game")
        case "payload": return qsTr("Payload")
        case "archive": return qsTr("Archive")
        }
        return typeText
    }
    // Why it does not go to the console, in words; empty when it may.
    property string whyText: ""
    // An installed game whose update is on the console too.
    readonly property bool updated: (info.parts || []).some(function (p) { return p.what === "update" })
    readonly property bool pending: info.kind === "installed" && info.lacks > 0

    // The tags on the cover, in words (also read with the tile's name).
    readonly property var coverTags: [
        // This PC has an update or add-ons the console does not have.
        pending || (pieces.length > 0 && info.state === "missing")
            ? { text: qsTr("%n missing", "", info.lacks), tone: "info", icon: "download" } : null,
        pieces.length > 0 && info.state === "complete" ? { text: qsTr("Complete"), tone: "ok", icon: "check" } : null,
        pieces.length > 0 && info.state === "nogame" ? { text: qsTr("The game is missing"), tone: "warn", icon: "warning" } : null,
        (info.kind === "installed" || pieces.length > 0) && info.state === "queued"
            ? { text: qsTr("In the queue"), tone: "info", icon: "arrow-up-down" } : null,
        pieces.length > 0 && info.state === "type" ? { text: qsTr("Only for PS5"), tone: "warn", icon: "warning" } : null,
        // One that stands by itself.
        whyText.length > 0 && info.installed !== true
            ? { text: whyText, tone: info.why === "installed" ? "ok" : info.why === "queued" ? "info" : "warn",
                icon: info.why === "installed" ? "check" : info.why === "queued" ? "arrow-up-down" : "warning" } : null,
        // A package of this PC whose game the console has (the console's own
        // list is all installed: said there by the place).
        !pending && info.installed === true && info.kind !== "installed"
            ? { text: card.updated ? qsTr("Updated") : qsTr("Installed"), tone: "ok", icon: "check" } : null,
        // The first part of a package split into parts: said, and whether
        // they can be joined.
        (info.parts || 0) > 0 && typeof info.parts === "number"
            ? { text: qsTr("%n part(s)", "", info.parts), tone: info.partsProblem ? "warn" : "info",
                icon: info.partsProblem ? "warning" : "copy" } : null,
        // An archive: its password, a volume missing, or how many it has.
        info.kind === "archive"
            ? (info.archiveLocked ? { text: qsTr("Password"), tone: "warn", icon: "lock" }
               : (info.volumeMissing || "").length > 0 ? { text: qsTr("Volume missing"), tone: "warn", icon: "warning" }
               : (info.volumes || 0) > 1 ? { text: qsTr("%n volume(s)", "", info.volumes), tone: "info", icon: "archive" }
               : null)
            : null
    ].filter(function (t) { return t !== null })
    Accessible.description: coverTags.map(function (t) { return t.text })
                                     .concat([meta, metaTrailing, subtitle]).filter(function (part) {
        return part.length > 0
    }).join(", ")

    // The cover fills the whole picture (the details show it whole).
    CoverArt {
        anchors.fill: parent
        crop: true
        radius: card.artRadius
        picture: card.info.picture || ""
        placeholder: card.info.placeholder || "bd"
        // Said once: not under the disc when the caption says it.
        label: card.info.platform ? "" : card.typeText
    }

    // Picked: the selection's edge around the cover.
    Rectangle {
        anchors.fill: parent
        visible: card.picking && card.checked
        radius: card.artRadius
        color: "transparent"
        border.width: 2 * Theme.hairline
        border.color: Theme.selectionEdge
    }
    // Picking: the round mark, filled when picked.
    Rectangle {
        visible: card.picking
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.margins: Theme.space2
        width: Theme.tagHeight
        height: Theme.tagHeight
        radius: Theme.corner(height)
        color: card.checked ? Theme.buttonPrimaryFill : Theme.surfaceOverlay
        border.width: card.checked ? 0 : 2 * Theme.hairline
        border.color: Theme.strokeControl
        Icon {
            anchors.centerIn: parent
            visible: card.checked
            name: "check"
            size: Theme.iconInline
            color: Theme.buttonPrimaryText
        }
    }

    // The tags along the cover's top, each on a solid chip so it reads on
    // any picture; the last that does not fit is cut with "…".
    Row {
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.margins: Theme.space2
        anchors.rightMargin: card.picking ? Theme.space2 + Theme.tagHeight + Theme.space2 : Theme.space2
        spacing: Theme.space1
        Repeater {
            model: card.coverTags
            ShelfTile.CoverTag {
                required property var modelData
                text: modelData.text
                tone: modelData.tone
                iconName: modelData.icon
                maximumWidth: Math.max(0, parent.width - x)
            }
        }
    }
}
