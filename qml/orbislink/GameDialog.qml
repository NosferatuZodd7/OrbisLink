// SPDX-License-Identifier: AGPL-3.0-or-later
//
// One disc (or several selected ones): what it is, and the three things
// that can be done with it.
//
// * Convert and install: the disc becomes a PS4 package, goes to the
//   console over FTP — its own memory, a USB drive or the extended
//   storage — and is installed there.
// * Convert only: the package stays in the output folder (for consoles
//   without a jailbreak, or to install later).
// * Send disc file: the image as it is, over FTP.
//
// Laid out as the games page's other dialogs: an eyebrow and the title, the
// cover beside a ledger of facts (mono where they are technical), banners
// for what needs saying, the choices, and the actions in the footer.
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import QtQuick.Layouts

GlassDialog {
    id: dialog
    // With two modal windows open, Qt 6.4 gives the wheel to neither.
    modal: !classic.editing

    property var items: []
    readonly property bool single: items.length === 1
    readonly property var game: single ? items[0] : null
    readonly property bool allConvertible: {
        for (var i = 0; i < items.length; ++i)
            if (!items[i].convertible)
                return false
        return items.length > 0
    }
    readonly property bool installerUp: app.installerState === "available"
    readonly property bool ftpUp: app.canUseFtp
    readonly property bool hasOutput: games.outputFolder.length > 0

    // Something was started with the games on screen.
    signal started()

    function begin(list) {
        items = list
        reuse = true
        titleInput.text = list.length === 1 ? list[0].title : ""
        if (ftpUp)
            games.checkDrives()
        open()
    }
    function driveMissing(id) {
        return id !== "internal" && games.drives.checked === true && games.drives[id] !== true
    }

    function paths() {
        var out = []
        for (var i = 0; i < items.length; ++i)
            out.push(items[i].path)
        return out
    }

    function run(install) {
        if (!hasOutput) {
            pendingAction = install ? "install" : "convert"
            outputDialog.open()
            return
        }
        games.convert(paths(), install, single ? [titleInput.text] : [], reusing)
        started()
        close()
    }
    // Packages made before for these discs, in the output folder: they can
    // be sent as they are instead of being made again.
    readonly property var existingPackages: {
        var out = []
        if (!hasOutput)
            return out
        for (var i = 0; i < items.length; ++i) {
            var file = games.existingPackage(items[i].path, single ? titleInput.text : items[i].title)
            if (file.length > 0)
                out.push(file)
        }
        return out
    }
    property bool reuse: true
    readonly property bool reusing: reuse && existingPackages.length > 0

    // What to do once an output folder is chosen ("install", "convert" or
    // nothing, when the folder was only being changed).
    property string pendingAction: ""

    eyebrow: !dialog.single ? qsTr("PS1/PS2 converter")
           : dialog.game.platform === "ps2" ? qsTr("PS2 disc") : qsTr("PS1 disc")
    title: dialog.single ? dialog.game.title : qsTr("%n game(s) selected", "", dialog.items.length)

    contentItem: Flickable {
        id: flick
        // The room the window leaves under the header and over the footer.
        implicitHeight: Math.min(body.implicitHeight,
                                 (dialog.parent ? dialog.parent.height : Theme.dialogMaxHeight)
                                 - 2 * Theme.space6 - dialog.implicitHeaderHeight - dialog.implicitFooterHeight
                                 - dialog.topPadding - dialog.bottomPadding)
        clip: true
        contentWidth: width
        contentHeight: body.implicitHeight
        boundsBehavior: Flickable.StopAtBounds
        // In the window's padding, never over a field, and in sight when
        // there is more than shows.
        ScrollBar.vertical: ScrollBar {
            parent: flick.parent
            x: flick.x + flick.width + (Theme.dialogPadding - width) / 2
            y: flick.y
            height: flick.height
            policy: flick.contentHeight > flick.height ? ScrollBar.AlwaysOn : ScrollBar.AsNeeded
        }

        ColumnLayout {
            id: body
            width: flick.width
            spacing: Theme.space4

            // ── what it is: the cover beside a ledger of its facts
            RowLayout {
                visible: dialog.single
                Layout.fillWidth: true
                spacing: Theme.space5

                // The game's cover, from the collection by its serial.
                CoverArt {
                    Layout.alignment: Qt.AlignTop
                    Layout.preferredWidth: Theme.gameCover
                    Layout.preferredHeight: Theme.gameCover + Theme.space12
                    crop: true
                    radius: Theme.radiusRow
                    readonly property var game: dialog.game || ({})
                    picture: dialog.single && shelf.coverRevision >= 0
                             ? shelf.cover(game.platform || "", game.serial || "") : ""
                    placeholder: game.platform === "ps2" ? "dvd" : "cd"
                    label: game.platform === "ps2" ? "PS2" : "PS1"
                }

                Column {
                    id: facts
                    Layout.fillWidth: true
                    Layout.alignment: Qt.AlignTop
                    Repeater {
                        model: dialog.single ? [
                            [qsTr("Platform"), dialog.game.platform === "ps2" ? "PlayStation 2" : "PlayStation", false],
                            [qsTr("Serial"), dialog.game.serial.length > 0 ? dialog.game.serial : qsTr("not found"),
                             dialog.game.serial.length > 0],
                            [qsTr("Region"), dialog.game.region.length > 0 ? dialog.game.region : "—", false],
                            [qsTr("File"), dialog.game.fileName, true],
                            [qsTr("Size"), dialog.game.sizeText + " · ." + dialog.game.format
                             + (dialog.game.discs > 1 ? " · " + qsTr("%n discs", "", dialog.game.discs) : ""), true],
                            [qsTr("Folder"), dialog.game.folder, true]
                        ] : []
                        delegate: ShelfTile.FactRow {
                            required property var modelData
                            width: facts.width
                            label: modelData[0]
                            value: modelData[1]
                            mono: modelData[2]
                        }
                    }
                }
            }

            // Several: their names.
            Text {
                visible: !dialog.single
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                maximumLineCount: 6
                elide: Text.ElideRight
                color: Theme.textPrimary
                font: Theme.typeBody
                text: dialog.items.map(function (g) { return g.title }).join(", ")
            }

            // ── the name it will have on the console
            ColumnLayout {
                visible: dialog.single
                Layout.fillWidth: true
                spacing: Theme.space2
                Eyebrow {
                    text: qsTr("Name on the console")
                }
                StyledField {
                    id: titleInput
                    Layout.fillWidth: true
                    maximumLength: 120
                }
            }

            // ── what the game needs of its emulator
            ClassicSettings {
                id: classic
                path: dialog.single && dialog.allConvertible ? dialog.game.path : ""
                name: titleInput.text
                onEdited: dialog.reuse = false
                Layout.fillWidth: true
            }

            // ── where the packages go
            RowLayout {
                Layout.fillWidth: true
                spacing: Theme.space3
                Icon {
                    name: "folder"
                    size: Theme.iconControl
                    color: Theme.textSecondary
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 0
                    Text {
                        text: qsTr("Packages are saved in")
                        color: Theme.textSecondary
                        font: Theme.typeCaption
                    }
                    ElideText {
                        Layout.fillWidth: true
                        text: dialog.hasOutput ? games.outputFolder : qsTr("no folder chosen yet")
                        color: dialog.hasOutput ? Theme.textPrimary : Theme.warnText
                        font: dialog.hasOutput ? Theme.typeMonoSmall : Theme.typeBody
                        elide: Text.ElideMiddle
                    }
                }
                StyledButton {
                    text: qsTr("Change…")
                    chip: true
                    onClicked: { dialog.pendingAction = ""; outputDialog.open() }
                }
            }

            // ── made before: send it as it is, or make it again
            Banner {
                visible: dialog.existingPackages.length > 0
                Layout.fillWidth: true
                tone: "ok"
                iconName: "package"
                text: dialog.single
                    ? qsTr("This game was converted before: %1 is in the folder.")
                        .arg((dialog.existingPackages[0] || "").split(/[\\/]/).pop())
                    : qsTr("%n of these games were converted before; their packages are in the folder.",
                           "", dialog.existingPackages.length)
                SegmentedControl {
                    model: [qsTr("Use the existing package"), qsTr("Convert again")]
                    currentIndex: dialog.reuse ? 0 : 1
                    onActivated: function (index) { dialog.reuse = index === 0 }
                }
            }

            // ── a disc that cannot be converted, and why
            Banner {
                visible: !dialog.allConvertible
                Layout.fillWidth: true
                tone: "warn"
                text: (dialog.single && (dialog.game.problem || "").length > 0 ? dialog.game.problem
                       : qsTr("The serial of this disc could not be read, so it cannot be converted.")) + " "
                      + qsTr("The disc file can still be sent as it is.")
            }

            // ── where it goes: the console in use, or why nothing can be sent
            Banner {
                Layout.fillWidth: true
                tone: dialog.ftpUp ? "info" : "warn"
                iconName: dialog.ftpUp ? "unlock" : "warning"
                text: dialog.ftpUp
                    ? qsTr("Sends to %1 (%2)%3.").arg(app.consoleName).arg(app.consoleAddress)
                          .arg(app.jailbreaks[app.consoleAddress] ? " · " + app.jailbreaks[app.consoleAddress] : "")
                    : app.consoleAddress.length > 0
                    ? qsTr("Not connected to %1: sending and installing need its FTP (a jailbreak such as "
                           + "GoldHEN). Converting works without a console.").arg(app.consoleName)
                    : qsTr("No console yet: sending and installing need one with FTP (a jailbreak such as "
                           + "GoldHEN). Converting works without a console.")
                StyledButton {
                    visible: !dialog.ftpUp && app.consoleAddress.length > 0
                    text: qsTr("Look again")
                    chip: true
                    onClicked: app.checkServicesNow()
                }
            }

            // ── how the package gets to the console
            ColumnLayout {
                Layout.fillWidth: true
                spacing: Theme.space2
                visible: dialog.ftpUp
                // Where on the console it goes, and is installed from: the
                // label in its column, the chips wrapping beside it.
                RowLayout {
                    Layout.fillWidth: true
                    spacing: Theme.space3
                    Text {
                        Layout.alignment: Qt.AlignTop
                        Layout.preferredHeight: Theme.chipHeight
                        verticalAlignment: Text.AlignVCenter
                        text: qsTr("On the console:")
                        color: Theme.textSecondary
                        font: Theme.typeBody
                    }
                    Flow {
                        id: storageRow
                        Layout.fillWidth: true
                        spacing: Theme.space2
                        Repeater {
                            model: [
                                { id: "internal", label: qsTr("Its memory"), icon: "hard-drive" },
                                { id: "usb", label: qsTr("USB drive"), icon: "hard-drive" },
                                { id: "ext", label: qsTr("Extended storage"), icon: "hard-drive" }
                            ]
                            StyledButton {
                                required property var modelData
                                chip: true
                                maximumWidth: storageRow.width
                                iconName: games.storage === modelData.id ? "check" : modelData.icon
                                primary: games.storage === modelData.id
                                text: modelData.label + (dialog.driveMissing(modelData.id) ? "  ·  " + qsTr("not found") : "")
                                ToolTip.visible: hovered
                                ToolTip.delay: Theme.tooltipDelay
                                ToolTip.text: dialog.driveMissing(modelData.id)
                                              ? qsTr("Nothing shows on it: plug it in (an empty drive works too). Goes to %1")
                                                .arg(games.folderFor(modelData.id))
                                              : qsTr("Goes to %1").arg(games.folderFor(modelData.id))
                                onClicked: games.setStorage(modelData.id)
                            }
                        }
                    }
                }
                RowLayout {
                    Layout.fillWidth: true
                    spacing: Theme.space2
                    Icon {
                        name: "info"
                        size: Theme.iconInline
                        color: Theme.textSecondary
                        Layout.alignment: Qt.AlignTop
                        Layout.topMargin: Math.round((Theme.lineCaption - height) / 2)
                    }
                    Text {
                        Layout.fillWidth: true
                        wrapMode: Text.WordWrap
                        color: Theme.textSecondary
                        font: Theme.typeCaption
                        lineHeightMode: Text.FixedHeight
                        lineHeight: Theme.lineCaption
                        text: (games.assetsState === "ready" || dialog.reusing ? ""
                               : qsTr("The first conversion also downloads the emulator files (about 109 MB, "
                                      + "only once). ")) + (!dialog.ftpUp
                            ? qsTr("The console has no FTP right now (it needs a jailbreak: GoldHEN or "
                                   + "etaHEN). Convert only, and install the package later.")
                            : (dialog.reusing
                               ? qsTr("Send and install: the package already in the folder goes to %1 on the "
                                      + "console and is installed, without converting the disc again.")
                               : qsTr("Convert and install: the package is made here, sent to %1 on the console "
                                      + "and installed."))
                              .arg(games.storageFolder)
                              + " " + (app.installsFromConsole
                                       ? qsTr("The PS5 installs it from there; the copy stays until you delete it.")
                                       : qsTr("The copy there is deleted once installed."))
                              + (dialog.installerUp ? ""
                                 : " " + (app.installsFromConsole
                                          ? qsTr("The installer is not answering: turn on DPI v2 in etaHEN (DPI_v2=1); "
                                                 + "the install waits in the queue until then.")
                                          : qsTr("Open Remote Package Installer on the console for that last step (it "
                                                 + "waits in the queue until then)."))))
                    }
                }
            }
        }
    }

    footer: GlassDialog.Footer {
        leading: StyledButton {
            text: qsTr("Send disc file")
            iconName: "disc"
            enabled: dialog.ftpUp
            ToolTip.visible: hovered
            ToolTip.delay: Theme.tooltipDelay
            ToolTip.text: dialog.ftpUp ? qsTr("The disc image as it is, over FTP, to the folder the file list is in")
                                       : qsTr("The console has no FTP right now")
            onClicked: { games.sendToConsole(dialog.paths()); dialog.started(); dialog.close() }
        }
        StyledButton {
            visible: !dialog.reusing
            text: qsTr("Convert only")
            // Without a console, it is the thing to do.
            primary: !dialog.ftpUp
            enabled: dialog.allConvertible
            onClicked: dialog.run(false)
        }
        StyledButton {
            text: dialog.reusing ? qsTr("Send and install") : qsTr("Convert and install")
            iconName: "package-plus"
            primary: dialog.ftpUp
            enabled: (dialog.allConvertible || dialog.reusing) && dialog.ftpUp
            ToolTip.visible: hovered && !dialog.ftpUp
            ToolTip.delay: Theme.tooltipDelay
            ToolTip.text: qsTr("The console has no FTP right now")
            onClicked: dialog.run(true)
        }
    }

    FolderDialog {
        id: outputDialog
        title: qsTr("Where to save the packages")
        currentFolder: games.folderUrl(games.outputFolder)
        onAccepted: {
            games.setOutputFolder(selectedFolder)
            if (dialog.pendingAction.length > 0)
                dialog.run(dialog.pendingAction === "install")
        }
    }
}
