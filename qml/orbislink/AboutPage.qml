// SPDX-License-Identifier: AGPL-3.0-or-later
//
// About OrbisLink: the app itself, centred (the logo, its name, one line,
// its version, channel and licence as tags, Check for updates and where its
// source is), who made it — the team's mark and Claude, side by side, the
// credit block as the owner keeps it — and the work it stands on, one row
// each on a card, each opening what OrbisLink uses.
//
// Claude is credited in words: Anthropic's logo is theirs to place.
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

ColumnLayout {
    id: about

    // Asks the settings dialog to look for a new version now.
    signal checkUpdates()

    Layout.fillWidth: true
    spacing: 0

    readonly property var settings: app.settingsMap()
    readonly property string repository: settings.updateRepository !== undefined ? settings.updateRepository : ""
    readonly property string repositoryUrl: repository.length > 0 ? "https://github.com/" + repository : ""
    readonly property bool testing: settings.updateChannel === "testing"

    // The console providers OrbisLink talks to, each with the versions its
    // interface was checked at (docs/PROVIDERS.md). Generic is OrbisLink's own.
    readonly property var providerCredits: {
        var urls = {
            nova: "https://github.com/NosferatuZodd7/NOVA-SDK",
            goldhen: "https://github.com/flatz/ps4_remote_pkg_installer",
            nexhen: "https://github.com/ItsJokerZz/nexHEN",
            etahen: "https://github.com/etaHEN/etaHEN",
            prospero: "https://github.com/notmaj0r/ProsperoMgr"
        }
        var out = []
        var items = app.consoleProviders()
        for (var i = 0; i < items.length; ++i) {
            var id = items[i].id
            if (!urls[id])
                continue
            out.push({ name: items[i].name, url: urls[id], version: items[i].versions,
                       what: id === "nova"
                             ? qsTr("Console provider: the NOVA Bridge's protocol, through NOVA-SDK's client · Apache-2.0")
                             : qsTr("Console provider: its interface, for interoperability; none of its code is in OrbisLink") })
        }
        return out
    }

    // ── The hero: the logo, the name, the line, the facts, the ways on.
    ColumnLayout {
        Layout.fillWidth: true
        spacing: Theme.space2

        Image {
            Layout.alignment: Qt.AlignHCenter
            Layout.preferredWidth: Theme.space12 * 2
            Layout.preferredHeight: Theme.space12 * 2
            source: "qrc:/icons/app/256.png"
            sourceSize.width: 256
            sourceSize.height: 256
            smooth: true
            mipmap: true
        }
        Text {
            textFormat: Text.PlainText
            Layout.alignment: Qt.AlignHCenter
            text: "OrbisLink"
            color: Theme.textPrimary
            // A name, not a place.
            font: Theme.marks ? Theme.typeConsoleKind : Theme.typeTitle
            Accessible.role: Accessible.Heading
            Accessible.name: text
        }
        Text {
            textFormat: Text.PlainText
            Layout.fillWidth: true
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.WordWrap
            text: qsTr("Remote Play, packages, files, saves and homebrew for the PS4 and the PS5, "
                       + "from one window.")
            color: Theme.textSecondary
            font: Theme.typeBody
        }
        Row {
            Layout.alignment: Qt.AlignHCenter
            Layout.topMargin: Theme.space1
            spacing: Theme.space2
            Tag { text: "v" + app.version; mono: true; tone: "accent" }
            Tag {
                text: about.testing ? qsTr("Testing channel") : qsTr("Stable channel")
                tone: about.testing ? "warn" : "neutral"
            }
            Tag { text: "AGPL-3.0-or-later"; mono: true }
        }
        // The ways on, in a row that wraps, centred.
        Flow {
            id: heroActions
            readonly property real lineWidth: {
                var sum = 0, n = 0
                for (var i = 0; i < children.length; ++i)
                    if (children[i].visible) {
                        sum += children[i].implicitWidth
                        ++n
                    }
                return Math.ceil(sum + Math.max(0, n - 1) * spacing)
            }
            Layout.alignment: Qt.AlignHCenter
            Layout.topMargin: Theme.space2
            Layout.preferredWidth: Math.min(lineWidth + 1, about.width)
            spacing: Theme.space2
            StyledButton {
                maximumWidth: about.width
                iconName: app.updateState === "checking" ? "loader" : "refresh"
                text: qsTr("Check for updates")
                enabled: app.updateState !== "checking" && app.updateState !== "downloading"
                onClicked: about.checkUpdates()
            }
            StyledButton {
                visible: about.repositoryUrl.length > 0
                subtle: true
                maximumWidth: about.width
                iconName: "external-link"
                text: qsTr("Source code")
                ToolTip.visible: hovered
                ToolTip.delay: Theme.tooltipDelay
                ToolTip.text: about.repositoryUrl
                onClicked: Qt.openUrlExternally(about.repositoryUrl)
            }
            StyledButton {
                visible: about.repositoryUrl.length > 0
                subtle: true
                maximumWidth: about.width
                iconName: "package"
                text: qsTr("Releases")
                onClicked: Qt.openUrlExternally(about.repositoryUrl + "/releases")
            }
        }
        Text {
            textFormat: Text.PlainText
            Layout.fillWidth: true
            visible: app.updateMessage.length > 0
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.WordWrap
            text: app.updateMessage
            color: app.updateState === "error" ? Theme.errorText
                 : app.updateState === "available" ? Theme.okText
                 : Theme.textSecondary
            font: Theme.typeCaption
        }
    }

    // ── Who made it: the team's mark and Claude, side by side, centred on
    // the page's one ornate pane.
    Plate {
        Layout.fillWidth: true
        Layout.topMargin: Theme.space6
        selected: !Theme.accentLabels
        implicitHeight: makersColumn.implicitHeight + 56
        color: Theme.surfaceRaised

        ColumnLayout {
            id: makersColumn
            anchors.centerIn: parent
            spacing: 16

            // "Made by" between two short champagne hairlines that fade outwards.
            RowLayout {
                Layout.alignment: Qt.AlignHCenter
                spacing: 12
                Rectangle {
                    Layout.preferredWidth: 48
                    Layout.preferredHeight: 1
                    gradient: Gradient {
                        orientation: Gradient.Horizontal
                        GradientStop { position: 0.0; color: Theme.alpha(Theme.textSecondary, 0) }
                        GradientStop { position: 1.0; color: Theme.alpha(Theme.textSecondary, 0.7) }
                    }
                }
                Eyebrow { text: qsTr("Made by") }
                Rectangle {
                    Layout.preferredWidth: 48
                    Layout.preferredHeight: 1
                    gradient: Gradient {
                        orientation: Gradient.Horizontal
                        GradientStop { position: 0.0; color: Theme.alpha(Theme.textSecondary, 0.7) }
                        GradientStop { position: 1.0; color: Theme.alpha(Theme.textSecondary, 0) }
                    }
                }
            }

            RowLayout {
                id: makers
                Layout.alignment: Qt.AlignHCenter
                spacing: 32

                // The team.
                ColumnLayout {
                    spacing: 12
                    Image {
                        Layout.alignment: Qt.AlignHCenter
                        Layout.preferredWidth: 260
                        Layout.preferredHeight: 120
                        fillMode: Image.PreserveAspectFit
                        source: "qrc:/icons/creator-wordmark.png"
                        sourceSize.width: 780
                        smooth: true
                        mipmap: true
                    }
                    Text {
                        textFormat: Text.PlainText
                        Layout.alignment: Qt.AlignHCenter
                        text: qsTr("Creator · design and direction")
                        color: Theme.textSecondary
                        font: Theme.typeCaption
                    }
                }

                Text {
                    textFormat: Text.PlainText
                    Layout.alignment: Qt.AlignVCenter
                    Layout.bottomMargin: 24
                    text: "×"
                    color: Theme.textSecondary
                    font.family: Theme.fontDisplay
                    font.pixelSize: 36
                    font.weight: Font.Light
                }

                // Claude, in words: Anthropic's logo is theirs to place.
                ColumnLayout {
                    spacing: 12
                    Item {
                        Layout.alignment: Qt.AlignHCenter
                        Layout.preferredWidth: 150
                        Layout.preferredHeight: 120
                        Column {
                            anchors.centerIn: parent
                            spacing: 2
                            Text {
                                textFormat: Text.PlainText
                                anchors.horizontalCenter: parent.horizontalCenter
                                text: "Claude"
                                color: Theme.textPrimary
                                font.family: Theme.fontDisplay
                                font.pixelSize: 48
                                font.weight: Font.Bold
                                font.letterSpacing: -1
                            }
                            Eyebrow {
                                anchors.horizontalCenter: parent.horizontalCenter
                                text: "Anthropic"
                                color: Theme.textSecondary
                            }
                        }
                    }
                    Text {
                        textFormat: Text.PlainText
                        Layout.alignment: Qt.AlignHCenter
                        text: qsTr("Code, written together with AI")
                        color: Theme.textSecondary
                        font: Theme.typeCaption
                    }
                }
            }
        }
    }

    // ── The work it stands on: one row each on a card, the name in its
    // column, what it is for, and the version OrbisLink uses in the mono.
    Eyebrow {
        Layout.fillWidth: true
        Layout.topMargin: Theme.space6
        Layout.bottomMargin: Theme.space2
        text: qsTr("With thanks to")
    }

    Plate {
        Layout.fillWidth: true
        implicitHeight: thanksColumn.implicitHeight

        Column {
            id: thanksColumn
            width: parent.width

            Repeater {
                model: [
                    // version: what OrbisLink actually uses (a submodule pin, a commit read for a port, a
                    // download pin); empty where there is no version to give (services, references).
                    // Keep chiaki-ng in step with the submodule and GarlicTransfer with saves/garlic_helper.h.
                    { name: "chiaki-ng", what: qsTr("Remote Play · AGPL-3.0"), version: "v1.10.1 · f30da0a",
                      url: "https://github.com/streetpea/chiaki-ng/tree/f30da0aaeb96fc0026cc03683153f682352e7d7c" },
                    { name: "Qt 6", what: qsTr("The interface · LGPL-3.0"), version: app.qtVersion,
                      url: "https://www.qt.io/" },
                    { name: "LibOrbisPkg (maxton)", what: qsTr("The fake package builder, ported to C++ · LGPL-3.0"),
                      version: "", url: "https://github.com/maxton/LibOrbisPkg" },
                    { name: "PS4 PKG Tool (pearlxcore)", what: qsTr("Package checks and organising · GPL-3.0"),
                      version: "", url: "https://github.com/pearlxcore/PS4PKGTool" },
                    { name: "easy-ps2-fpkg · PS Classics fPKG Builder · PS2-Configs", what: qsTr("How PS1/PS2 packages are made"),
                      version: "PS Classics v1", url: "https://github.com/SvenGDK/PS-Classics-fPKG-Builder/releases/tag/v1" },
                    { name: "GoldHEN · etaHEN · OnionHEN", what: qsTr("The consoles' homebrew enablers and their cheats"),
                      version: "", url: "https://github.com/GoldHEN/GoldHEN" },
                    { name: "Apollo Save Tool (bucanero)", what: qsTr("param.sfo PARAMS patches and the keyset to firmware table, ported · GPL-3.0"),
                      version: "83e9912",
                      url: "https://github.com/bucanero/apollo-ps4/tree/83e9912b31fa06ad59cbc24dd17ba31e06cb406d" },
                    { name: "GarlicTransfer (earthonion)", what: qsTr("The PS5 save helper: downloaded when asked, not part of OrbisLink · GPL-3.0"),
                      version: "44126f8",
                      url: "https://github.com/earthonion/GarlicTransfer/tree/44126f8eb4167804335894c8558e6e6302daed0f" },
                    { name: "prosperostore.net · PKG-Zone", what: qsTr("The homebrew stores"), version: "",
                      url: "https://prosperostore.net/" },
                    { name: "Figtree · JetBrains Mono", what: qsTr("Typefaces · SIL OFL 1.1"), version: "",
                      url: "https://github.com/erikdkennedy/figtree" },
                    { name: "Barlow Condensed · Share Tech Mono · Shippori Mincho B1 · EB Garamond",
                      what: qsTr("Typefaces · SIL OFL 1.1"), version: "", url: "https://fonts.google.com/" },
                    { name: "Lucide", what: qsTr("Icons · ISC"), version: "", url: "https://lucide.dev/" },
                    { name: "FFmpeg · SDL2 · libcurl · OpenSSL", what: qsTr("Video, controllers and the network"),
                      version: app.ffmpegVersion, url: "https://ffmpeg.org/" }
                ].concat(about.providerCredits)
                // Each row opens what OrbisLink uses: the repository, release or commit.
                delegate: Item {
                    id: credit
                    required property var modelData
                    required property int index
                    readonly property real nameWidth: Math.min(Theme.fieldNameWidth + Theme.space10 + Theme.space4,
                                                               Math.round(width * 0.4))
                    width: thanksColumn.width
                    height: Math.max(Theme.rowHeight, Math.max(creditName.implicitHeight, creditWhat.implicitHeight) + 2 * Theme.space3)
                    activeFocusOnTab: true
                    Accessible.role: Accessible.Link
                    Accessible.name: modelData.name
                    Accessible.description: modelData.what
                    Accessible.onPressAction: Qt.openUrlExternally(modelData.url)
                    Keys.onReturnPressed: Qt.openUrlExternally(modelData.url)
                    Keys.onSpacePressed: Qt.openUrlExternally(modelData.url)

                    Rectangle {
                        anchors.fill: parent
                        anchors.leftMargin: Theme.space1
                        anchors.rightMargin: Theme.space1
                        anchors.topMargin: Theme.space1 / 2
                        anchors.bottomMargin: Theme.space1 / 2
                        radius: Theme.radiusRow
                        color: Theme.hoverFill
                        visible: creditHover.hovered
                    }
                    Rectangle {
                        visible: credit.index > 0
                        width: credit.width
                        height: Theme.hairline
                        color: Theme.divider
                    }
                    Text {
                        id: creditName
                        textFormat: Text.PlainText
                        x: Theme.cardPadding
                        y: Theme.space3
                        width: credit.nameWidth - Theme.space4
                        wrapMode: Text.WordWrap
                        text: credit.modelData.name
                        color: Theme.textPrimary
                        font: Theme.typeBodyStrong
                    }
                    Column {
                        id: creditWhat
                        x: Theme.cardPadding + credit.nameWidth
                        y: Theme.space3
                        width: credit.width - x - Theme.cardPadding
                        spacing: 2
                        Text {
                            textFormat: Text.PlainText
                            width: parent.width
                            wrapMode: Text.WordWrap
                            text: credit.modelData.what
                            color: Theme.textSecondary
                            font: Theme.typeBody
                        }
                        Text {
                            textFormat: Text.PlainText
                            width: parent.width
                            visible: credit.modelData.version.length > 0
                            wrapMode: Text.WrapAtWordBoundaryOrAnywhere
                            text: credit.modelData.version
                            color: Theme.accentText
                            font: Theme.typeMonoSmall
                        }
                    }
                    HoverHandler { id: creditHover; cursorShape: Qt.PointingHandCursor }
                    TapHandler { onTapped: Qt.openUrlExternally(credit.modelData.url) }
                    FocusRing {
                        gap: 0
                        radius: Theme.radiusRow
                        visible: credit.activeFocus
                    }
                }
            }
        }
    }

    // The licence, last, quietly centred.
    Text {
        textFormat: Text.PlainText
        Layout.fillWidth: true
        Layout.topMargin: Theme.space4
        wrapMode: Text.WordWrap
        horizontalAlignment: Text.AlignHCenter
        text: qsTr("OrbisLink is free software: you can share and change it under the GNU Affero General "
                   + "Public License, version 3 or later. No Sony firmware, emulator or game is part of it.")
        color: Theme.textSecondary
        font: Theme.typeCaption
    }
    Text {
        textFormat: Text.PlainText
        Layout.fillWidth: true
        Layout.topMargin: Theme.space2
        wrapMode: Text.WordWrap
        horizontalAlignment: Text.AlignHCenter
        text: qsTr("PlayStation, PS4, PS5, DualShock, DualSense and Remote Play are trademarks of Sony Interactive "
                   + "Entertainment. OrbisLink is not affiliated with or endorsed by it.")
        color: Theme.textSecondary
        font: Theme.typeCaption
    }
}
