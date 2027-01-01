// SPDX-License-Identifier: AGPL-3.0-or-later
//
// What one PS1/PS2 game needs of its emulator, in plain words: everything on
// Automatic until the user says otherwise. Kept by the game's serial
// (games.setClassicSettings) as soon as it is chosen, and used by every
// conversion of that game from then on.
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import QtQuick.Layouts

RowLayout {
    id: panel
    objectName: "classicSettings"

    // The game's "path", as games.games has it.
    property string path: ""
    // Shown in the window's title.
    property string name: ""
    property var values: ({})
    // Whether the emulator files have a 16:9 patch for this disc.
    property bool wide: false
    // The other patches made for it ([{ name, about }]), and what there is to say of them.
    property var patches: []
    property string patchNote: ""
    property string patchRefused: ""
    property string problem: ""
    // Its window is open.
    readonly property bool editing: window.visible
    readonly property bool ps2: values.platform === "ps2"
    // How many things differ from Automatic.
    readonly property int chosen: {
        var n = 0
        var keys = ["emulator", "displayMode", "quality", "widescreen", "plain", "apart", "pad", "lines", "icon",
                    "patches", "sixtyHertz", "skipLogos", "script"]
        for (var i = 0; i < keys.length; ++i)
            if (values[keys[i]])
                ++n
        return n
    }

    visible: values.platform !== undefined
    spacing: 12

    onPathChanged: reload()
    function reload() {
        values = path.length > 0 ? games.classicSettings(path) : ({})
        problem = ""
    }
    function openSettings() {
        reload()
        lines.text = values.lines || ""
        wide = false
        patches = []
        patchRefused = ""
        patchNote = ps2 ? qsTr("Looking on GitHub for patches made for this disc, by its serial and checksum…") : ""
        if (ps2)
            games.checkWidescreen(path)
        window.open()
    }
    function closeSettings() {
        problem = "" // the lines are looked at again
        window.close()
    }
    function set(key, value) {
        var next = {}
        for (var k in values)
            next[k] = values[k]
        next[key] = value
        problem = games.setClassicSettings(path, next)
        if (problem.length > 0)
            return false
        values = games.classicSettings(path) // with what there is to say of them
        return true
    }
    // Refused, it is said beside the patches: `problem` is for the lines.
    function tryOut(key, value) {
        var done = set(key, value)
        patchRefused = problem
        problem = ""
        return done
    }
    function hasPatch(name) { return (values.patches || "").split("\n").indexOf(name) >= 0 }
    function setPatch(name, on) {
        var names = (values.patches || "").split("\n").filter(function (n) { return n.length > 0 && n !== name })
        return tryOut("patches", (on ? names.concat([name]) : names).join("\n"))
    }

    component Choice: RowLayout {
        id: choice
        property string label
        property string key
        property var options: [] // [[value, text], …]
        spacing: 12
        Layout.fillWidth: true
        Text {
            textFormat: Text.PlainText
            Layout.fillWidth: true
            text: choice.label
            color: Theme.textSecondary
            font.family: Theme.fontSans
            font.pixelSize: 13
            elide: Text.ElideRight
        }
        StyledCombo {
            Layout.preferredWidth: 280
            Accessible.name: choice.label
            model: choice.options.map(function (o) { return o[1] })
            currentIndex: {
                for (var i = 0; i < choice.options.length; ++i)
                    if (choice.options[i][0] === (panel.values[choice.key] || ""))
                        return i
                return 0
            }
            onActivated: function (index) { panel.set(choice.key, choice.options[index][0]) }
        }
    }
    component Note: Text {
        textFormat: Text.PlainText
        Layout.fillWidth: true
        wrapMode: Text.WordWrap
        color: Theme.textSecondary
        font.family: Theme.fontSans
        font.pixelSize: 11
    }

    Connections {
        target: games
        function onWidescreenChecked(path, available, patches, note) {
            if (path !== panel.path)
                return
            panel.wide = available
            panel.patches = patches
            panel.patchNote = note
        }
    }

    ColumnLayout {
        Layout.fillWidth: true
        spacing: 2
        Eyebrow { text: qsTr("Game settings") }
        Note {
            text: panel.chosen > 0 ? qsTr("%n thing(s) chosen by you", "", panel.chosen)
                : panel.values.known === true ? qsTr("Automatic, with settings known to help this game")
                : qsTr("Automatic")
        }
        Note {
            visible: (panel.values.notice || "").length > 0
            text: panel.values.notice || ""
        }
        Note {
            visible: panel.values.subchannel === true
            text: qsTr("The file beside this disc (.sbi or .sub) holds copy protection data that a package cannot "
                       + "carry: the game may stop partway.")
        }
    }
    StyledButton {
        chip: true
        text: qsTr("Change…")
        onClicked: panel.openSettings()
    }

    Dialog {
        id: window
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(560, parent.width - 32)
        height: Math.min(implicitHeight, parent.height - 32)
        modal: true
        padding: 0
        closePolicy: Popup.CloseOnEscape
        // The lines typed are kept however it closes. When one is refused it
        // stays, with why; closed again as it is, it goes without them.
        onClosed: {
            var text = lines.text.trim()
            if (panel.problem.length === 0 && text !== (panel.values.lines || "") && !panel.set("lines", text))
                open()
        }

        Overlay.modal: Rectangle { color: Theme.scrim }

        background: Plate {
            level: "secondary"
            radius: Theme.radiusDialog
            color: Theme.dialogFill
            border.color: Theme.light ? Qt.rgba(1, 1, 1, 1) : Theme.glassEdge
        }

        header: DialogHeader {
            eyebrow: qsTr("Game settings")
            title: panel.name
            dialog: window
        }

        contentItem: ScrollView {
            id: scroll
            clip: true
            contentWidth: availableWidth
            contentHeight: form.implicitHeight
            implicitHeight: form.implicitHeight
            onContentHeightChanged: lines.follow()
            ScrollBar.vertical.policy: contentHeight > height ? ScrollBar.AlwaysOn : ScrollBar.AsNeeded

            ColumnLayout {
                id: form
                x: Theme.dialogMargin
                width: scroll.availableWidth - Theme.dialogMargin * 2
                spacing: 10
                StyledCheck {
                    visible: panel.values.known === true
                    text: qsTr("Settings known to help this game")
                    checked: panel.values.plain !== true
                    onToggled: panel.set("plain", !checked)
                }
                StyledCheck {
                    visible: panel.values.discs > 1
                    text: qsTr("All %n discs in one package", "", panel.values.discs || 0)
                    checked: panel.values.apart !== true
                    onToggled: panel.set("apart", !checked)
                }
                Choice {
                    visible: !panel.ps2
                    label: qsTr("Controller")
                    key: "pad"
                    options: [["", qsTr("Automatic")],
                              ["stick", qsTr("Left stick works as the D-pad")],
                              ["analog", qsTr("Always analog")]]
                }
                Note {
                    visible: !panel.ps2
                    text: qsTr("“Left stick” is for the old games that know only the D-pad. “Always analog” is for games "
                               + "made for the DualShock that do not turn it on by themselves; it can confuse the others.")
                }

                StyledCheck {
                    visible: !panel.ps2 && (panel.values.video === "PAL" || panel.values.sixtyHertz === true)
                    text: qsTr("60 Hz for a European game")
                    checked: panel.values.sixtyHertz === true
                    onToggled: panel.set("sixtyHertz", checked)
                }
                Note {
                    visible: !panel.ps2 && panel.values.video === "PAL"
                    text: qsTr("About 20% faster, as the American version is: right for a game that was only slowed down for Europe. "
                               + "Others run too fast, or their films and music drift.")
                }
                StyledCheck {
                    visible: !panel.ps2
                    text: qsTr("Skip the PlayStation logos")
                    checked: panel.values.skipLogos === true
                    onToggled: panel.set("skipLogos", checked)
                }

                Choice {
                    label: qsTr("Picture quality")
                    key: "quality"
                    options: [["", qsTr("Automatic")],
                              ["sharp", panel.ps2 ? qsTr("Sharp pixels") : qsTr("Highest resolution")],
                              ["original", qsTr("Original resolution")]]
                }
                Note { text: qsTr("If the picture has lines or broken pieces, try the original resolution.") }

                Choice {
                    visible: panel.ps2
                    label: qsTr("Picture shape")
                    key: "displayMode"
                    options: [["", qsTr("Automatic")], ["full", qsTr("Whole screen")],
                              ["4:3", qsTr("4:3, as the original")], ["16:9", "16:9"]]
                }
                StyledCheck {
                    visible: panel.ps2 && (panel.wide || panel.values.widescreen === true)
                    text: qsTr("Wider view (16:9 patch made for this game)")
                    checked: panel.values.widescreen === true
                    onToggled: if (!panel.tryOut("widescreen", checked)) toggle()
                }
                Note {
                    visible: panel.ps2 && panel.patches.length > 0
                    text: qsTr("Patches for this disc from PCSX2's collection (github.com/PCSX2/pcsx2_patches), written again "
                               + "for this emulator. Experimental: try them one at a time.")
                }
                Repeater {
                    model: panel.ps2 ? panel.patches : []
                    ColumnLayout {
                        required property var modelData
                        objectName: "classicPatch"
                        Layout.fillWidth: true
                        spacing: 0
                        StyledCheck {
                            text: modelData.name
                            checked: panel.hasPatch(modelData.name)
                            onToggled: if (!panel.setPatch(modelData.name, checked)) toggle()
                        }
                        Note { text: modelData.about }
                    }
                }
                Note {
                    objectName: "classicPatchNote"
                    visible: text.length > 0
                    text: panel.patchRefused || panel.patchNote
                }
                Choice {
                    visible: panel.ps2 && (panel.values.emulators || []).length > 1
                    label: qsTr("Emulator")
                    key: "emulator"
                    options: [["", qsTr("Automatic")]].concat(
                        (panel.values.emulators || []).map(function (name) { return [name, name] }))
                }
                Note {
                    visible: panel.ps2 && (panel.values.emulators || []).length > 1
                    text: qsTr("If a game stops or misbehaves, the other emulator is worth a try.")
                }

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 12
                    Text {
                        Layout.fillWidth: true
                        text: panel.values.icon ? panel.values.icon.split(/[\\/]/).pop()
                                                : qsTr("Picture on the console: the game's cover")
                        textFormat: Text.PlainText
                        color: Theme.textSecondary
                        font.family: Theme.fontSans
                        font.pixelSize: 13
                        elide: Text.ElideMiddle
                    }
                    StyledButton {
                        visible: (panel.values.icon || "").length > 0
                        chip: true
                        text: qsTr("Use the cover")
                        onClicked: { panel.set("icon", ""); panel.set("background", "") }
                    }
                    StyledButton {
                        chip: true
                        text: qsTr("Choose a picture…")
                        onClicked: pictureDialog.open()
                    }
                }

                RowLayout {
                    visible: !panel.ps2
                    Layout.fillWidth: true
                    spacing: 12
                    Text {
                        Layout.fillWidth: true
                        text: panel.values.script ? panel.values.script.split(/[\\/]/).pop()
                                                  : qsTr("Lua script for this game: none")
                        textFormat: Text.PlainText
                        color: Theme.textSecondary
                        font.family: Theme.fontSans
                        font.pixelSize: 13
                        elide: Text.ElideMiddle
                    }
                    StyledButton {
                        visible: (panel.values.script || "").length > 0
                        chip: true
                        text: qsTr("Use none")
                        onClicked: panel.set("script", "")
                    }
                    StyledButton {
                        chip: true
                        text: qsTr("Choose a script…")
                        onClicked: scriptDialog.open()
                    }
                }

                Note { text: qsTr("Lines for the emulator's config, one option each (for those who know them)") }
                TextArea {
                    id: lines
                    objectName: "classicLines"
                    Layout.fillWidth: true
                    Layout.preferredHeight: Math.max(64, implicitHeight)
                    Accessible.name: qsTr("Lines for the emulator's config")
                    placeholderText: "--option=value"
                    placeholderTextColor: Theme.textSecondary
                    color: Theme.textSecondary
                    font.family: Theme.fontMono
                    font.pixelSize: 12
                    wrapMode: TextArea.WrapAnywhere
                    selectByMouse: true
                    onTextChanged: panel.problem = ""
                    // The line being written stays in sight.
                    onCursorRectangleChanged: follow()
                    function follow() {
                        if (!activeFocus)
                            return
                        var top = y + cursorRectangle.y - padding
                        var bottom = y + cursorRectangle.y + cursorRectangle.height + padding
                        var view = scroll.contentItem
                        view.contentY = Math.max(bottom - view.height, Math.min(top, view.contentY))
                    }
                    background: Rectangle {
                        radius: 10
                        color: "transparent"
                        border.width: 1
                        border.color: lines.activeFocus ? Theme.accent : Theme.glassEdge
                    }
                }
                Note {
                    text: qsTr("Used the next time the game is converted.")
                }
                Note {
                    visible: !panel.ps2
                    text: qsTr("A game that was already started on the console may keep its old settings there until its application "
                               + "data is deleted. Its saves may go with it: copy them first.")
                }
            }
        }

        footer: Item {
            implicitHeight: Math.max(Theme.dialogFooter, refused.implicitHeight + 24)
            // Why a choice or a line cannot be used, in sight when Done does not close.
            Note {
                id: refused
                visible: panel.problem.length > 0
                anchors.left: parent.left
                anchors.leftMargin: Theme.dialogMargin
                anchors.right: done.left
                anchors.rightMargin: 12
                anchors.verticalCenter: parent.verticalCenter
                color: Theme.error
                font.pixelSize: 12
                // It quotes the line, which may have no spaces.
                wrapMode: Text.Wrap
                text: panel.problem
            }
            StyledButton {
                id: done
                anchors.right: parent.right
                anchors.rightMargin: Theme.dialogMargin
                anchors.verticalCenter: parent.verticalCenter
                text: qsTr("Done")
                primary: true
                onClicked: panel.closeSettings()
            }
        }
    }
    FileDialog {
        id: scriptDialog
        title: qsTr("Choose a script…")
        nameFilters: [qsTr("Lua scripts (*.lua)")]
        onAccepted: panel.tryOut("script", games.localPath(selectedFile))
    }
    FileDialog {
        id: pictureDialog
        title: qsTr("Choose a picture…")
        nameFilters: [qsTr("Pictures (*.png *.jpg *.jpeg *.webp *.bmp)")]
        onAccepted: {
            var file = games.localPath(selectedFile)
            if (panel.set("icon", file))
                panel.set("background", file)
        }
    }
}
