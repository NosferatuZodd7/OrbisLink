// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The sidebar: a chrome pane on the left. From the top, the logo (the way
// home); the pages, "Consoles" first, and "Remote Play" while a session runs;
// the transfers and the log; at the foot the looks, the settings and the
// fold. The console in use is in the toolbar, not here.
//
// The current page sits on one selection pill with an azure mark, which
// slides to the next page. Folded (a narrow window, or by choice) only the
// icons stay, each named in a tooltip to the right of the sidebar. Nothing is
// lost: every page and tool is one click away in both.
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

Plate {
    id: nav
    level: "chrome"

    property bool compact: false
    // The queue's count and whether the transfers' pane is open (Main.qml).
    property int transfers: 0
    property bool transfersOpen: false
    property bool transfersAllowed: true

    signal foldToggled()
    signal transfersToggled()
    signal settingsRequested()
    signal logRequested()
    signal customThemeRequested()

    readonly property bool live: window.anyStreaming
    // The console in use has no FTP answering (checked, not still being
    // checked): the pages that read it over FTP say so in the list.
    readonly property bool noFtp: app.consoles.length > 0
                                  && (app.ftpState === "unavailable" || app.ftpState === "not-applicable")
    readonly property string noFtpHint: qsTr("The console's FTP is not answering: this page shows only what is "
                                             + "on this PC until it does.")
    // The page lit: the one open over the picture, or in the main area.
    readonly property string current: window.overSection.length > 0 ? window.overSection : window.view
    // The pane's inner edge: items and the foot keep this from its sides.
    readonly property int inset: Theme.space3
    // The notes in words only when every one fits beside its name; else all
    // are dots (one look down the list, in pt-PT too).
    readonly property bool notesFit: [savesItem, trophiesItem, payloadsItem]
        .every(function (i) { return i.note.length === 0 || i.noteFits })

    // A tooltip to the right of the sidebar (a folded item's name, a hint).
    component SideTip: ToolTip {
        id: tip
        x: parent ? parent.width + nav.inset + Theme.space2 : 0
        y: parent ? Math.round((parent.height - height) / 2) : 0
        delay: Theme.tooltipDelay
        padding: Theme.space2
        leftPadding: Theme.space3
        rightPadding: Theme.space3
        contentItem: Text {
            text: tip.text
            // Console text can be in it: never markup.
            textFormat: Text.PlainText
            color: Theme.textPrimary
            font: Theme.typeCaption
            wrapMode: Text.WordWrap
            width: Math.min(implicitWidth, Theme.stateViewWidth - Theme.space10)
        }
        background: Plate {
            level: "overlay"
            radius: Theme.radiusRow
        }
    }

    // One page or tool.
    component NavItem: Item {
        id: item
        property string iconName: ""
        property string text: ""
        property string hint: ""
        // The page shown (the sliding pill is under it).
        property bool selected: false
        // Not usable just now (the tooltip says why): drawn quieter.
        property bool muted: false
        property int badge: 0
        // A session runs: a live dot and the word.
        property bool live: false
        // A quiet word at the right: what the page lacks just now ("no
        // FTP"). Folded, or when the name needs the room, a dot.
        property string note: ""
        signal clicked()

        Layout.fillWidth: true
        implicitHeight: Theme.navItemHeight
        Accessible.role: Accessible.Button
        Accessible.name: text + (badge > 0 ? " (" + badge + ")" : "")
        Accessible.description: [live ? qsTr("live") : "", hint, note].filter(function (part) { return part.length > 0 }).join(" — ")
        Accessible.onPressAction: item.clicked()
        Accessible.selected: selected
        activeFocusOnTab: visible
        Keys.onReturnPressed: item.clicked()
        Keys.onEnterPressed: item.clicked()
        Keys.onSpacePressed: item.clicked()

        readonly property bool hovered: mouse.containsMouse
        // The note in words only when the name still fits beside it (a long
        // name in pt-PT); otherwise a dot, never cutting the name.
        readonly property bool noteFits: Theme.space4 + Theme.iconNav + Theme.space3 + navLabel.implicitWidth
                                         + Theme.space2 + noteTag.implicitWidth + Theme.space3 <= width
        // The same for the live word (pt-PT "em direto"): else the dot alone.
        readonly property bool liveFits: Theme.space4 + Theme.iconNav + Theme.space3 + navLabel.implicitWidth
                                         + Theme.space2 + livePulse.width + Theme.space1 + liveWord.implicitWidth
                                         + Theme.space3 <= width

        Rectangle {
            anchors.fill: parent
            radius: height / 2
            color: Theme.hoverFill
            visible: item.hovered && !item.selected
        }

        Icon {
            id: glyph
            x: nav.compact ? Math.round((parent.width - width) / 2) : Theme.space4
            anchors.verticalCenter: parent.verticalCenter
            name: item.iconName
            size: Theme.iconNav
            color: item.selected ? Theme.accent
                 : item.muted ? Theme.textTertiary
                 : item.hovered ? Theme.textPrimary : Theme.textSecondary
        }
        Text {
            id: navLabel
            visible: !nav.compact
            anchors.left: glyph.right
            anchors.leftMargin: Theme.space3
            anchors.right: marks.left
            anchors.rightMargin: Theme.space2
            anchors.verticalCenter: parent.verticalCenter
            text: item.text
            color: item.selected ? Theme.selectionText
                 : item.muted ? Theme.textTertiary
                 : item.hovered ? Theme.textPrimary : Theme.textSecondary
            font: Theme.typeLabel
            elide: Text.ElideRight
        }
        Row {
            id: marks
            visible: !nav.compact
            anchors.right: parent.right
            anchors.rightMargin: Theme.space3
            anchors.verticalCenter: parent.verticalCenter
            spacing: Theme.space2
            Rectangle {
                visible: item.note.length > 0 && !nav.notesFit && item.badge === 0
                anchors.verticalCenter: parent.verticalCenter
                width: Theme.space2
                height: width
                radius: width / 2
                color: Theme.textSecondary
            }
            Tag {
                id: noteTag
                visible: item.note.length > 0 && nav.notesFit
                anchors.verticalCenter: parent.verticalCenter
                text: item.note
            }
            Tag {
                visible: item.badge > 0
                anchors.verticalCenter: parent.verticalCenter
                text: item.badge
            }
            Row {
                visible: item.live
                anchors.verticalCenter: parent.verticalCenter
                spacing: Theme.space1
                Pulse {
                    id: livePulse
                    anchors.verticalCenter: parent.verticalCenter
                    tone: Theme.ok
                }
                Text {
                    id: liveWord
                    visible: item.liveFits
                    anchors.verticalCenter: parent.verticalCenter
                    text: qsTr("live")
                    color: Theme.okText
                    font: Theme.typeCaption
                }
            }
        }
        // Folded: the count, the live dot or the note's dot at the icon's corner.
        Rectangle {
            visible: nav.compact && (item.badge > 0 || item.live || item.note.length > 0)
            x: glyph.x + glyph.width - Theme.space1
            y: glyph.y - Theme.space1
            width: item.badge > 0 ? Math.max(Theme.space4, foldCount.implicitWidth + Theme.space2) : Theme.space2
            height: item.badge > 0 ? Theme.space4 : Theme.space2
            radius: height / 2
            color: item.badge > 0 ? Theme.accent : item.live ? Theme.ok : Theme.textSecondary
            Text {
                id: foldCount
                visible: item.badge > 0
                anchors.centerIn: parent
                text: item.badge
                color: Theme.onAccent
                font: Theme.typeCaption
            }
        }

        MouseArea {
            id: mouse
            anchors.fill: parent
            hoverEnabled: true
            cursorShape: Qt.PointingHandCursor
            onClicked: item.clicked()
        }
        // Inside the pill: the list clips what is outside.
        FocusRing {
            gap: 0
            visible: item.activeFocus
        }
        readonly property bool noteHidden: item.note.length > 0 && (nav.compact || !nav.notesFit)
        SideTip {
            visible: (item.hovered || item.activeFocus) && text.length > 0
            text: [nav.compact ? item.text : "", item.live && (nav.compact || !item.liveFits) ? qsTr("live") : "", item.hint, item.noteHidden ? item.note : ""]
                  .filter(function (part) { return part.length > 0 }).join(" — ")
                  + (item.note.length > 0 ? "\n" + nav.noFtpHint : "")
        }
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.topMargin: Theme.space4
        anchors.bottomMargin: nav.inset
        anchors.leftMargin: nav.inset
        anchors.rightMargin: nav.inset
        spacing: 0

        // ── The logo: the way home.
        RowLayout {
            Layout.fillWidth: true
            Layout.bottomMargin: Theme.space5
            Layout.leftMargin: nav.compact ? 0 : Theme.space1
            spacing: Theme.space3
            LogoButton {
                Layout.alignment: nav.compact ? Qt.AlignHCenter : Qt.AlignLeft
                size: Theme.iconHero
                onClicked: window.showHome()
            }
            Text {
                visible: !nav.compact
                Layout.fillWidth: true
                text: "OrbisLink"
                color: Theme.textPrimary
                font: Theme.typeHeading
                elide: Text.ElideRight
            }
        }

        Flickable {
            Layout.fillWidth: true
            Layout.fillHeight: true
            contentHeight: middle.implicitHeight
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            interactive: contentHeight > height

            // The page shown: one pill with the azure mark, sliding from one
            // page to the next (still under Motion Off).
            Rectangle {
                readonly property Item target: [consolesItem, gamesItem, storeItem, savesItem, trophiesItem,
                                                payloadsItem, shadowMountItem, sessionItem]
                    .filter(function (i) { return i.visible && i.selected })[0] || null
                visible: target !== null
                width: middle.width
                y: target ? target.y : 0
                height: Theme.navItemHeight
                radius: height / 2
                color: Theme.selectionFill
                Behavior on y { NumberAnimation { duration: Theme.normal; easing.type: Easing.BezierSpline; easing.bezierCurve: Theme.ease } }
                Rectangle {
                    x: Math.floor((Theme.space4 - width) / 2)
                    anchors.verticalCenter: parent.verticalCenter
                    width: Theme.markWidth
                    height: Theme.space4
                    radius: width / 2
                    color: Theme.accent
                }
            }

            ColumnLayout {
                id: middle
                width: parent.width
                spacing: Theme.space1

                // ── The pages.
                NavItem {
                    id: consolesItem
                    iconName: "monitor"
                    text: qsTr("Consoles")
                    hint: qsTr("Every console, and Remote Play")
                    selected: nav.current === "home" && !nav.live
                    // During a session the picture has the main area: the
                    // consoles open in Settings, as the chip's menu does.
                    onClicked: nav.live ? window.openSettings(0) : window.showHome()
                }
                NavItem {
                    id: gamesItem
                    iconName: "disc"
                    text: qsTr("Games")
                    hint: games.available ? qsTr("Every game and app in the console's library, and the PS1/PS2 converter")
                                          : qsTr("Every game and app in the console's library")
                    selected: nav.current === "games"
                    onClicked: window.goTo("games")
                }
                NavItem {
                    id: storeItem
                    visible: typeof store !== "undefined" && store !== null
                    iconName: "store"
                    text: qsTr("Homebrew store")
                    hint: qsTr("Find PS5 homebrew apps and install them on the console")
                    selected: nav.current === "store"
                    onClicked: window.goTo("store")
                }
                NavItem {
                    id: savesItem
                    iconName: "archive"
                    text: qsTr("Save vault")
                    hint: qsTr("Back up the console's saves on this PC")
                    note: nav.noFtp ? qsTr("no FTP") : ""
                    selected: nav.current === "saves"
                    onClicked: window.goTo("saves")
                }
                NavItem {
                    id: trophiesItem
                    iconName: "trophy"
                    text: qsTr("Trophy vault")
                    hint: qsTr("The console's trophies, read from it and kept on this PC")
                    note: nav.noFtp ? qsTr("no FTP") : ""
                    selected: nav.current === "trophies"
                    onClicked: window.goTo("trophies")
                }
                NavItem {
                    id: payloadsItem
                    iconName: "zap"
                    text: qsTr("Payloads")
                    hint: qsTr("See and manage the console's payloads and plugins, and run one now")
                    note: nav.noFtp ? qsTr("no FTP") : ""
                    selected: nav.current === "payloads"
                    onClicked: window.goTo("payloads")
                }
                NavItem {
                    id: shadowMountItem
                    // Only in builds with it (ORBISLINK_WITH_SHADOWMOUNT), on a PS5.
                    visible: typeof shadowMount !== "undefined" && shadowMount !== null && shadowMount.ps5
                    iconName: "hard-drive"
                    text: qsTr("ShadowMountPlus")
                    hint: qsTr("Its games, moves between drives, uploads and settings · Experimental")
                    selected: nav.current === "shadowmount"
                    onClicked: window.goTo("shadowmount")
                }
                // Only while a session runs: the picture, back in the main area.
                NavItem {
                    id: sessionItem
                    visible: nav.live
                    iconName: "play"
                    text: qsTr("Remote Play")
                    hint: qsTr("The session is still running")
                    live: true
                    selected: nav.current === "home"
                    onClicked: window.showHome()
                }

                // ── The transfers.
                EngravedRule {
                    Layout.fillWidth: true
                    Layout.leftMargin: Theme.space2
                    Layout.rightMargin: Theme.space2
                    Layout.topMargin: Theme.space1
                    Layout.bottomMargin: Theme.space1
                }
                NavItem {
                    iconName: "arrow-up-down"
                    text: qsTr("Transfers")
                    hint: nav.transfersAllowed ? qsTr("The queue and the console's files (F9)") : window.panelLockReason
                    // Open or shut is the toolbar button's to show: one pill in the list.
                    Accessible.checkable: true
                    Accessible.checked: nav.transfersOpen
                    muted: !nav.transfersAllowed
                    badge: nav.transfers
                    onClicked: nav.transfersToggled()
                }
                NavItem {
                    iconName: "log"
                    text: qsTr("Log and diagnostics")
                    hint: qsTr("Ctrl+L")
                    onClicked: nav.logRequested()
                }
            }
        }

        // ── The foot: the looks, the settings, the fold.
        ThemeSwitcher {
            // In a short window the pages come first: the looks are also in
            // Settings → Appearance.
            visible: nav.height >= (nav.compact ? 700 : 600)
            Layout.fillWidth: !nav.compact
            Layout.alignment: Qt.AlignHCenter
            Layout.topMargin: Theme.space3
            Layout.bottomMargin: Theme.space3
            vertical: nav.compact
            onCustomRequested: nav.customThemeRequested()
        }
        RowLayout {
            visible: !nav.compact
            Layout.fillWidth: true
            spacing: Theme.space1
            NavItem {
                iconName: "settings"
                text: qsTr("Settings")
                hint: qsTr("Ctrl+,")
                onClicked: nav.settingsRequested()
            }
            StyledToolButton {
                iconName: "chevron-left"
                ToolTip.visible: hovered
                ToolTip.delay: Theme.tooltipDelay
                ToolTip.text: qsTr("Fold the navigation")
                onClicked: nav.foldToggled()
            }
        }
        ColumnLayout {
            visible: nav.compact
            Layout.alignment: Qt.AlignHCenter
            spacing: Theme.space1
            StyledToolButton {
                Layout.alignment: Qt.AlignHCenter
                iconName: "settings"
                ToolTip.visible: hovered
                ToolTip.delay: Theme.tooltipDelay
                ToolTip.text: qsTr("Settings") + " — " + qsTr("Ctrl+,")
                onClicked: nav.settingsRequested()
            }
            StyledToolButton {
                Layout.alignment: Qt.AlignHCenter
                iconName: "chevron-right"
                ToolTip.visible: hovered
                ToolTip.delay: Theme.tooltipDelay
                ToolTip.text: qsTr("Open the navigation")
                onClicked: nav.foldToggled()
            }
        }
    }
}
