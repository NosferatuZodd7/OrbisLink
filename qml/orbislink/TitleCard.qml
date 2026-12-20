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
    subtitle: [info.titleId || "", info.version ? "v" + info.version : ""].filter(function (part) {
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
    // An installed game whose update is on the console too.
    readonly property bool updated: (info.parts || []).some(function (p) { return p.what === "update" })
    readonly property bool pending: (info.pendingPaths || []).length > 0

    // The tags on the cover, in words (also read with the tile's name).
    readonly property var coverTags: [
        // This PC has an update or add-ons the console does not have.
        pending ? { text: (info.installed === true ? qsTr("Installed") + " · " : "")
                          + (info.pendingUpdate ? qsTr("update on PC") : qsTr("add-on on PC")),
                    tone: "info", icon: "download" } : null,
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
        radius: height / 2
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
