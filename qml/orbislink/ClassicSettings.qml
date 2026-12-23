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

    // The game's "path", as games.games has it.
    property string path: ""
    // Shown in the window's title.
    property string name: ""
    property var values: ({})
    // Whether the emulator files have a 16:9 patch for this disc.
    property bool wide: false
    property string problem: ""
    // Its window is open.
    readonly property bool editing: settings.visible
    readonly property bool ps2: values.platform === "ps2"
    // How many things differ from Automatic.
    readonly property int chosen: {
        var n = 0
        var keys = ["emulator", "displayMode", "quality", "widescreen", "plain", "apart", "pad", "lines", "icon"]
        for (var i = 0; i < keys.length; ++i)
            if (values[keys[i]])
                ++n
        return n
    }

    // Something was changed: a package made before no longer has it.
    signal edited()

    visible: values.platform !== undefined
    spacing: Theme.space3

    onPathChanged: reload()
    function reload() {
        values = path.length > 0 ? games.classicSettings(path) : ({})
        problem = ""
    }
    function openSettings() {
        reload()
        lines.text = values.lines || ""
        wide = false
        if (ps2)
            games.checkWidescreen(path)
        settings.open()
    }
    function set(key, value) {
        var next = {}
        for (var k in values)
            next[k] = values[k]
        next[key] = value
        problem = games.setClassicSettings(path, next)
        if (problem.length > 0)
            return false
        if ((values[key] || "") !== (value || ""))
            edited()
        values = next
        return true
    }

    component Choice: RowLayout {
        id: choice
        property string label
        property string key
        property var options: [] // [[value, text], …]
        spacing: Theme.space3
        Layout.fillWidth: true
        Text {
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
        function onWidescreenChecked(path, available) {
            if (path === panel.path)
                panel.wide = available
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
        objectName: "classicSettings"
        eyebrow: qsTr("Game settings")
        title: panel.name

        contentItem: Flickable {
            id: flick
            // The room the window leaves under the header and over the footer.
            implicitHeight: Math.min(body.implicitHeight,
                                     (settings.parent ? settings.parent.height : Theme.dialogMaxHeight)
                                     - 2 * Theme.space6 - settings.implicitHeaderHeight - settings.implicitFooterHeight
                                     - settings.topPadding - settings.bottomPadding)
            clip: true
            contentWidth: width
            contentHeight: body.implicitHeight
            onContentHeightChanged: lines.follow()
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
                spacing: Theme.space3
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
                    onToggled: panel.set("widescreen", checked)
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

                Note { text: qsTr("Lines for the emulator's config, one option each (for those who know them)") }
                TextArea {
                    id: lines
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
                        var top = y + cursorRectangle.y - padding
                        var bottom = y + cursorRectangle.y + cursorRectangle.height + padding
                        flick.contentY = Math.max(bottom - flick.height, Math.min(top, flick.contentY))
                    }
                    background: Rectangle {
                        color: Theme.surfaceSunken
                        // A field's edit edge, as StyledField draws it.
                        border.width: lines.activeFocus ? 2 * Theme.hairline : Theme.hairline
                        border.color: lines.activeFocus ? Theme.accent : Theme.strokeControl
                        radius: Theme.radiusRow
                    }
                }
                Note {
                    text: qsTr("Used the next time the game is converted. Choose “Convert again” if it was converted before.")
                }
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
                // Kept open, with why, when a line cannot be used.
                onClicked: if (panel.set("lines", lines.text.trim())) settings.close()
            }
        }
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
