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
    spacing: Theme.space3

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
    readonly property bool editing: settings.visible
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
        settings.open()
    }
    function closeSettings() {
        problem = "" // the lines are looked at again
        settings.close()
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

    // A choice, and under it, close, what helps to make it.
    component Choice: ColumnLayout {
        id: choice
        property string label
        property string key
        property var options: [] // [[value, text], …]
        property alias note: help.text
        spacing: Theme.space1
        Layout.fillWidth: true
        RowLayout {
            spacing: Theme.space3
            Text {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                text: choice.label
                color: Theme.textPrimary
                font: Theme.typeBody
                wrapMode: Text.WordWrap
            }
            StyledCombo {
                Layout.preferredWidth: Theme.settingsWideFieldWidth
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
        Note {
            id: help
            visible: text.length > 0
        }
    }
    component Note: Text {
        Layout.fillWidth: true
        wrapMode: Text.WordWrap
        textFormat: Text.PlainText
        color: Theme.textSecondary
        font: Theme.typeCaption
        lineHeightMode: Text.FixedHeight
        lineHeight: Theme.lineCaption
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
        spacing: Theme.space1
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

    GlassDialog {
        id: settings
        closePolicy: Popup.CloseOnEscape
        // The lines typed are kept however it closes. When one is refused it
        // stays, with why; closed again as it is, it goes without them.
        onClosed: {
            var text = lines.text.trim()
            if (panel.problem.length === 0 && text !== (panel.values.lines || "") && !panel.set("lines", text))
                open()
        }
        eyebrow: qsTr("Game settings")
        title: panel.name

        contentItem: GlassDialog.Body {
            id: form
            spacing: Theme.space4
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
                note: qsTr("“Left stick” is for the old games that know only the D-pad. “Always analog” is for games "
                           + "made for the DualShock that do not turn it on by themselves; it can confuse the others.")
            }
            ColumnLayout {
                visible: !panel.ps2 && (panel.values.video === "PAL" || panel.values.sixtyHertz === true)
                Layout.fillWidth: true
                spacing: Theme.space1
                StyledCheck {
                    text: qsTr("60 Hz for a European game")
                    checked: panel.values.sixtyHertz === true
                    onToggled: panel.set("sixtyHertz", checked)
                }
                Note {
                    visible: panel.values.video === "PAL"
                    text: qsTr("About 20% faster, as the American version is: right for a game that was only slowed down for Europe. "
                               + "Others run too fast, or their films and music drift.")
                }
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
                note: (panel.ps2 && panel.values.known !== true ? qsTr("Automatic is already the best this emulator gives.") + " " : "")
                      + qsTr("If the picture has lines or broken pieces, try the original resolution.")
            }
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
                    spacing: Theme.space1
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
                color: panel.patchRefused.length > 0 ? Theme.errorText : Theme.textSecondary
                text: panel.patchRefused || panel.patchNote
            }
            Choice {
                visible: panel.ps2 && (panel.values.emulators || []).length > 1
                label: qsTr("Emulator")
                key: "emulator"
                options: [["", qsTr("Automatic")]].concat(
                    (panel.values.emulators || []).map(function (name) { return [name, name] }))
                note: qsTr("If a game stops or misbehaves, the other emulator is worth a try.")
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: Theme.space2
                ElideText {
                    Layout.fillWidth: true
                    text: panel.values.icon ? panel.values.icon.split(/[\\/]/).pop()
                                            : qsTr("Picture on the console: the game's cover")
                    textFormat: Text.PlainText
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
                spacing: Theme.space2
                ElideText {
                    Layout.fillWidth: true
                    text: panel.values.script ? panel.values.script.split(/[\\/]/).pop()
                                              : qsTr("Lua script for this game: none")
                    textFormat: Text.PlainText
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

            ColumnLayout {
                Layout.fillWidth: true
                spacing: Theme.space1
                Note { text: qsTr("Lines for the emulator's config, one option each (for those who know them)") }
                TextArea {
                    id: lines
                    objectName: "classicLines"
                    onTextChanged: panel.problem = ""
                    Layout.fillWidth: true
                    Layout.preferredHeight: Math.max(Theme.space12 + Theme.space4, implicitHeight)
                    Accessible.name: qsTr("Lines for the emulator's config")
                    placeholderText: "--option=value"
                    placeholderTextColor: Theme.textTertiary
                    color: Theme.textPrimary
                    selectionColor: Theme.accentSubtle
                    selectedTextColor: Theme.textPrimary
                    font: Theme.typeMono
                    padding: Theme.space3
                    wrapMode: TextArea.WrapAnywhere
                    selectByMouse: true
                    // The line being written stays in sight.
                    onCursorRectangleChanged: follow()
                    function follow() {
                        if (!activeFocus)
                            return
                        var at = mapToItem(form, 0, 0).y + form.contentY
                        var top = at + cursorRectangle.y - padding
                        var bottom = at + cursorRectangle.y + cursorRectangle.height + padding
                        form.contentY = Math.max(bottom - form.height, Math.min(top, form.contentY))
                    }
                    background: Rectangle {
                        color: Theme.surfaceSunken
                        // A field's edit edge, as StyledField draws it.
                        border.width: lines.activeFocus ? 2 * Theme.hairline : Theme.hairline
                        border.color: lines.activeFocus ? Theme.accent : Theme.strokeControl
                        radius: Theme.radiusRow
                    }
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

        footer: GlassDialog.Footer {
            // Why a choice or a line cannot be used, where the eye is when Done does not close.
            leading: Note {
                visible: panel.problem.length > 0
                color: Theme.errorText
                text: panel.problem
                // It quotes the line, which may have no spaces.
                wrapMode: Text.Wrap
            }
            StyledButton {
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
        nameFilters: [qsTr("Pictures (%1)").arg(games.pictureTypes)]
        onAccepted: {
            var file = games.localPath(selectedFile)
            if (panel.set("icon", file))
                panel.set("background", file)
        }
    }
}
