// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Cheats and game patches for a game the console has installed: the cheat
// files GoldHEN's and etaHEN's lists have for it, with the cheats in each,
// sent to the console or taken off it; and on a PS4 the game patches of
// illusion0001's archive, each with its switch for GoldHEN. Laid out as the
// games page's other dialogs: the game as the eyebrow, the title in
// bold, its facts as tags, the lists in a sunken well.
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic
import QtQuick.Layouts

GlassDialog {
    id: dialog
    size: "large"
    height: Math.min(Theme.space12 * 14, parent.height - 2 * Theme.space6)

    property int tab: 0
    readonly property var game: cheats.game
    readonly property bool showPatches: cheats.patchesSupported && tab === 1
    // What the last action did, said in the footer (a notice would be
    // under the dialog).
    property string message: ""
    property bool messageError: false

    // Where it was opened from (the game's details): ‹ and Back go there.
    property var backTo: null

    function begin(card, from) {
        tab = 0
        message = ""
        backTo = from || null
        cheats.open(card)
        open()
    }
    function goBack() {
        var from = backTo
        close()
        if (from)
            from()
    }

    Connections {
        target: cheats
        function onFinished(message, error) {
            if (dialog.visible) {
                dialog.message = message
                dialog.messageError = error
            } else {
                toast.show(message, error)
            }
        }
    }

    // The game it is for, over what this is.
    eyebrow: dialog.game.title || dialog.game.titleId || ""
    title: cheats.patchesSupported ? qsTr("Cheats and patches") : qsTr("Cheats")
    header: DialogHeader {
        eyebrow: dialog.eyebrow
        title: dialog.title
        dialog: dialog
        backable: dialog.backTo !== null
        backText: qsTr("Back to the game")
        onBack: dialog.goBack()
    }
    // Nothing could be fetched and nothing is kept on this PC: the lists'
    // place shows the error, with Try again.
    readonly property bool listsFailed: cheats.offline && !cheats.loaded && !cheats.busy

    contentItem: ColumnLayout {
        spacing: Theme.space3

        // The game, where its cheats go, and the lists fetched again.
        RowLayout {
            Layout.fillWidth: true
            spacing: 10
            // The title ID, the version installed and what loads them, as
            // tags (the game's name is in the eyebrow above).
            Flow {
                Layout.fillWidth: true
                spacing: 6
                Tag {
                    visible: (dialog.game.titleId || "").length > 0
                    text: dialog.game.titleId || ""
                    mono: true
                }
                Tag {
                    visible: (dialog.game.version || "").length > 0
                    text: qsTr("version %1").arg(dialog.game.version || "")
                    mono: true
                }
                Tag {
                    text: cheats.ps5 ? qsTr("etaHEN (PS5)") : qsTr("GoldHEN (PS4)")
                    tone: "brass"
                }
            }
            StyledButton {
                chip: true
                iconName: "refresh"
                text: qsTr("Fetch the lists again")
                enabled: !cheats.busy
                onClicked: cheats.reload()
            }
        }

        TabBar {
            visible: cheats.patchesSupported
            Layout.fillWidth: false
            currentIndex: dialog.tab
            onCurrentIndexChanged: dialog.tab = currentIndex
            spacing: 0
            background: ShelfTile.TabTrack {}
            StyledTab {
                width: implicitWidth
                text: cheats.cheats.length > 0 ? qsTr("Cheats (%1)").arg(cheats.cheats.length) : qsTr("Cheats")
            }
            StyledTab {
                width: implicitWidth
                text: cheats.patches.length > 0 ? qsTr("Patches (%1)").arg(cheats.patches.length) : qsTr("Patches")
            }
        }

        // What could not be read, said once.
        Repeater {
            model: [
                cheats.offline && cheats.loaded
                    ? qsTr("The lists did not answer (%1): what is shown is the copy kept on this PC.").arg(cheats.error) : "",
                cheats.loaded && !cheats.consoleRead && !cheats.busy
                    ? qsTr("The console's FTP is not answering: what it already has could not be read.") : "",
                dialog.showPatches && cheats.consoleRead && !cheats.patchPlugin && cheats.patches.length > 0
                    ? qsTr("GoldHEN's game_patch plugin is not in plugins.ini: the patches do nothing until it is "
                           + "(Payloads page, GoldHEN plugins).") : ""
            ].filter(function (line) { return line.length > 0 })
            delegate: RowLayout {
                id: noticeRow
                required property string modelData
                Layout.fillWidth: true
                spacing: Theme.space2
                Icon {
                    Layout.alignment: Qt.AlignTop
                    Layout.topMargin: Math.round((Theme.lineCaption - height) / 2)
                    name: "warning"
                    size: Theme.iconInline
                    color: Theme.warn
                }
                Text {
                    Layout.fillWidth: true
                    text: noticeRow.modelData
                    color: Theme.warnText
                    font: Theme.typeCaption
                    wrapMode: Text.WordWrap
                }
            }
        }

        // ── the cheat files
        // Nothing fetched: the error in the lists' place.
        Item {
            visible: dialog.listsFailed
            Layout.fillWidth: true
            Layout.fillHeight: true
            StateView {
                anchors.centerIn: parent
                width: Math.min(parent.width, Theme.space12 * 10)
                kind: "error"
                title: qsTr("The lists could not be fetched")
                text: qsTr("Check this PC's internet connection, then try again.")
                details: cheats.error
                StyledButton {
                    primary: true
                    iconName: "refresh"
                    text: qsTr("Try again")
                    onClicked: cheats.reload()
                }
            }
        }

        Rectangle {
            visible: !dialog.showPatches && !dialog.listsFailed
            Layout.fillWidth: true
            Layout.fillHeight: true
            radius: Theme.radiusSmall + 2
            color: Theme.light ? Theme.alpha(Theme.ink, 0.04) : Qt.rgba(0, 0, 0, 0.16)
            border.width: 1
            border.color: Theme.glassEdge
            clip: true

            ListView {
                id: cheatList
                anchors.fill: parent
                anchors.margins: 6
                spacing: 6
                model: cheats.cheats
                ScrollBar.vertical: ScrollBar {}
                footer: Column {
                    width: cheatList.width - 8
                    topPadding: cheats.otherFiles.length > 0 ? 8 : 0
                    spacing: 4
                    Text {
                        visible: cheats.otherFiles.length > 0
                        leftPadding: 8
                        text: qsTr("Also on the console for this game")
                        color: Theme.textSecondary
                        font.pixelSize: 12
                        font.weight: Font.DemiBold
                    }
                    Repeater {
                        model: cheats.otherFiles
                        delegate: RowLayout {
                            id: otherRow
                            required property var modelData
                            width: parent.width
                            spacing: 8
                            Text {
                                Layout.fillWidth: true
                                leftPadding: 8
                                text: otherRow.modelData.name
                                color: Theme.text
                                font.pixelSize: 12
                                elide: Text.ElideMiddle
                            }
                            StyledButton {
                                chip: true
                                danger: true
                                iconName: "trash"
                                text: qsTr("Delete")
                                enabled: !cheats.busy
                                onClicked: cheats.removeCheat(otherRow.modelData.name)
                            }
                        }
                    }
                }
                delegate: Rectangle {
                    id: fileCard
                    required property var modelData
                    width: cheatList.width - 8
                    height: fileColumn.implicitHeight + 20
                    radius: Theme.radiusSmall
                    color: fileCard.modelData.installed ? Theme.alpha(Theme.ok, Theme.light ? 0.06 : 0.08) : Theme.panelFill
                    border.width: 1
                    border.color: fileCard.modelData.installed ? Theme.alpha(Theme.ok, 0.35) : Theme.glassEdge

                    ColumnLayout {
                        id: fileColumn
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.top: parent.top
                        anchors.margins: 10
                        spacing: 6
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 8
                            Tag {
                                text: fileCard.modelData.format
                                tone: "accent"
                                mono: true
                            }
                            Text {
                                text: qsTr("Version %1").arg(fileCard.modelData.version)
                                      + (fileCard.modelData.variant ? "  ·  " + fileCard.modelData.variant : "")
                                color: Theme.ink
                                font.family: Theme.fontDisplay
                                font.pixelSize: 15
                                font.weight: Font.Bold
                            }
                            Tag {
                                text: fileCard.modelData.exact ? qsTr("the version installed")
                                                               : qsTr("another version")
                                tone: fileCard.modelData.exact ? "ok" : "warn"
                            }
                            Item { Layout.fillWidth: true }
                            Tag {
                                visible: fileCard.modelData.installed
                                text: qsTr("On the console")
                                tone: "ok"
                                iconName: "check"
                            }
                            StyledButton {
                                chip: true
                                visible: fileCard.modelData.installed
                                danger: true
                                iconName: "trash"
                                text: qsTr("Delete")
                                enabled: !cheats.busy && cheats.consoleRead
                                onClicked: cheats.removeCheat(fileCard.modelData.consoleName)
                            }
                            StyledButton {
                                chip: true
                                visible: !fileCard.modelData.installed
                                primary: fileCard.modelData.exact
                                iconName: "upload"
                                text: qsTr("Send to the console")
                                enabled: !cheats.busy && cheats.consoleRead
                                onClicked: cheats.installCheat(fileCard.modelData.key)
                            }
                        }
                        Text {
                            Layout.fillWidth: true
                            visible: text.length > 0
                            text: fileCard.modelData.readable
                                  ? fileCard.modelData.cheats.map(function (c) { return c.name }).join("  ·  ")
                                  : fileCard.modelData.format === "MC4"
                                    ? qsTr("An MC4 file is encrypted: its cheats show in the console's menu.")
                                    : qsTr("Its cheats could not be read.")
                            color: Theme.textSecondary
                            font.pixelSize: 12
                            wrapMode: Text.WordWrap
                            maximumLineCount: 4
                            elide: Text.ElideRight
                        }
                        Text {
                            visible: fileCard.modelData.author.length > 0
                            text: qsTr("by %1").arg(fileCard.modelData.author)
                            color: Theme.textMuted
                            font.pixelSize: 11
                        }
                    }
                }
            }
            Text {
                anchors.centerIn: parent
                width: parent.width - 48
                visible: cheats.loaded && !cheats.busy && cheats.cheats.length === 0 && cheats.otherFiles.length === 0
                text: qsTr("The cheat lists have nothing for %1.").arg(dialog.game.titleId || "")
                color: Theme.textSecondary
                font.pixelSize: 13
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.WordWrap
            }
            Column {
                anchors.fill: parent
                anchors.margins: 6
                visible: cheats.busy && cheats.cheats.length === 0 && cheats.otherFiles.length === 0
                spacing: 6
                Repeater {
                    model: parent.visible ? 4 : 0
                    SkeletonRow {
                        required property int index
                        width: parent.width
                        implicitHeight: 84
                        delay: index * 80
                    }
                }
            }
        }

        // ── the game patches (PS4)
        Rectangle {
            visible: dialog.showPatches && !dialog.listsFailed
            Layout.fillWidth: true
            Layout.fillHeight: true
            radius: Theme.radiusSmall + 2
            color: Theme.light ? Theme.alpha(Theme.ink, 0.04) : Qt.rgba(0, 0, 0, 0.16)
            border.width: 1
            border.color: Theme.glassEdge
            clip: true

            ListView {
                id: patchList
                anchors.fill: parent
                anchors.margins: 6
                spacing: 2
                model: cheats.patches
                ScrollBar.vertical: ScrollBar {}
                delegate: Item {
                    id: patchRow
                    required property var modelData
                    required property int index
                    width: patchList.width - 8
                    height: patchColumn.implicitHeight + 16
                    ColumnLayout {
                        id: patchColumn
                        anchors.left: parent.left
                        anchors.right: patchSwitch.left
                        anchors.leftMargin: 10
                        anchors.rightMargin: 12
                        anchors.verticalCenter: parent.verticalCenter
                        spacing: 2
                        Text {
                            Layout.fillWidth: true
                            text: patchRow.modelData.name
                            color: Theme.text
                            font.pixelSize: 13
                            font.weight: Font.Medium
                            wrapMode: Text.WordWrap
                        }
                        Text {
                            Layout.fillWidth: true
                            visible: patchRow.modelData.note.length > 0
                            text: patchRow.modelData.note
                            color: Theme.textSecondary
                            font.pixelSize: 12
                            wrapMode: Text.WordWrap
                        }
                        Text {
                            Layout.fillWidth: true
                            text: [patchRow.modelData.author ? qsTr("by %1").arg(patchRow.modelData.author) : "",
                                   patchRow.modelData.appVersion.indexOf(".") > 0 ? "" : qsTr("every version")]
                                  .filter(function (part) { return part.length > 0 }).join("  ·  ")
                            visible: text.length > 0
                            color: Theme.textMuted
                            font.pixelSize: 11
                        }
                    }
                    StyledCheck {
                        id: patchSwitch
                        anchors.right: parent.right
                        anchors.rightMargin: 8
                        anchors.verticalCenter: parent.verticalCenter
                        width: 44
                        Layout.fillWidth: false
                        checked: patchRow.modelData.on
                        enabled: !cheats.busy && cheats.consoleRead
                        onToggled: cheats.setPatch(patchRow.modelData.key, checked)
                    }
                    Rectangle {
                        visible: patchRow.index < patchList.count - 1
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.leftMargin: 10
                        anchors.bottom: parent.bottom
                        height: 1
                        color: Theme.glassEdge
                    }
                }
            }
            Text {
                anchors.centerIn: parent
                width: parent.width - 48
                visible: cheats.loaded && !cheats.busy && cheats.patches.length === 0
                text: (dialog.game.version ? qsTr("The patch archive has nothing for version %1 of this game.").arg(dialog.game.version)
                                           : qsTr("The patch archive has nothing for this game."))
                      + (cheats.patchVersions.length > 0
                         ? "\n" + qsTr("It has patches for version %1.").arg(cheats.patchVersions.join(", ")) : "")
                color: Theme.textSecondary
                font.pixelSize: 13
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.WordWrap
            }
            Column {
                anchors.fill: parent
                anchors.margins: 6
                visible: cheats.busy && cheats.patches.length === 0
                spacing: 4
                Repeater {
                    model: parent.visible ? 7 : 0
                    SkeletonRow {
                        required property int index
                        width: parent.width
                        compact: true
                        implicitHeight: 44
                        delay: index * 60
                    }
                }
            }
        }

        // How the console uses them.
        Text {
            Layout.fillWidth: true
            text: dialog.showPatches
                  ? qsTr("A patch applies when the game starts: turn it on here, then start the game. "
                         + "GoldHEN's own menu turns the same switches on and off.")
                  : cheats.ps5
                    ? qsTr("etaHEN reads new cheat files when it starts, or after “Reload cheats” in its toolbox; "
                           + "they only work for the version of the game they say.")
                    : qsTr("In the game, hold Share for GoldHEN's cheat menu. A cheat file only works for the version "
                           + "of the game it says, and GoldHEN loads one format per version.")
            color: Theme.textSecondary
            font: Theme.typeCaption
            wrapMode: Text.WordWrap
        }
    }

    footer: GlassDialog.Footer {
        // What it is doing, or what the last action did.
        leading: [
            Spinner {
                visible: cheats.busy
                Layout.alignment: Qt.AlignVCenter
            },
            Icon {
                visible: !cheats.busy && dialog.message.length > 0
                Layout.alignment: Qt.AlignVCenter
                name: dialog.messageError ? "warning" : "check-circle"
                size: Theme.iconInline
                color: dialog.messageError ? Theme.error : Theme.ok
            },
            Text {
                Layout.fillWidth: true
                Layout.alignment: Qt.AlignVCenter
                text: cheats.busy ? cheats.status
                      : dialog.message.length > 0 ? dialog.message
                      : dialog.showPatches
                        ? qsTr("%n patch(es) on", "", cheats.patches.filter(function (p) { return p.on }).length)
                        : cheats.exactCheats > 0 ? qsTr("%n file(s) for the version installed", "", cheats.exactCheats)
                        : ""
                color: !cheats.busy && dialog.message.length > 0
                       ? (dialog.messageError ? Theme.errorText : Theme.textPrimary) : Theme.textSecondary
                font: Theme.typeCaption
                wrapMode: Text.WordWrap
                maximumLineCount: 2
                elide: Text.ElideRight
            }
        ]
        StyledButton {
            visible: dialog.backTo !== null
            text: qsTr("Back")
            iconName: "chevron-left"
            onClicked: dialog.goBack()
        }
        StyledButton {
            text: qsTr("Close")
            onClicked: dialog.close()
        }
    }
}
