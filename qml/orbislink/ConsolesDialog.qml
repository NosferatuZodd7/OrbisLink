// SPDX-License-Identifier: AGPL-3.0-or-later
//
// A game of this PC for several consoles at once: what each would get, those
// that cannot take it now apart, with why. None comes chosen.
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

GlassDialog {
    id: dialog
    title: qsTr("Install on which consoles?")
    eyebrowAsIs: true // a game's name

    property string key: ""
    property var chosen: ({})
    readonly property var choices: shelf.consoleChoices
    readonly property var going: choices.filter(function (one) { return one.can && chosen[one.id] === true })
                                        .map(function (one) { return one.id })

    function ask(card) {
        key = card.key
        eyebrow = card.title || card.name || ""
        chosen = ({})
        shelf.readConsoles(key)
        open()
    }

    contentItem: GlassDialog.Body {
        spacing: Theme.space3
        Text {
            textFormat: Text.PlainText
            Layout.fillWidth: true
            text: qsTr("Each console gets only what it lacks of this game. The one in use stays the same, and two are sent to at a time.")
            color: Theme.textSecondary
            font: Theme.typeBody
            lineHeightMode: Text.FixedHeight
            lineHeight: Theme.lineBody
            wrapMode: Text.WordWrap
        }
        Repeater {
            model: [true, false]
            delegate: ColumnLayout {
                id: group
                required property var modelData
                readonly property var rows: dialog.choices.filter(function (one) { return (one.can || one.reading) === modelData })
                visible: rows.length > 0
                Layout.fillWidth: true
                spacing: Theme.space1
                Text {
                    textFormat: Text.PlainText
                    Layout.leftMargin: Theme.accentLabels ? 0 : Theme.space2
                    visible: !group.modelData
                    text: qsTr("Not now")
                    color: Theme.groupLabelText
                    font: Theme.typeGroupLabel
                }
                Rectangle {
                    Layout.fillWidth: true
                    implicitHeight: list.implicitHeight
                    radius: Theme.radiusRow
                    color: Theme.surfaceSunken
                    border.width: Theme.hairline
                    border.color: Theme.strokeSubtle
                    Column {
                        id: list
                        width: parent.width
                        Repeater {
                            model: group.rows.length
                            delegate: PickRow {
                                required property int index
                                readonly property var one: group.rows[index] || ({})
                                width: list.width
                                name: (one.name || "") + (one.address ? " · " + one.address : "")
                                note: [one.inUse ? qsTr("In use now") : "", one.says || ""]
                                      .filter(function (t) { return t.length > 0 }).join(" · ")
                                size: one.platform || ""
                                can: one.can === true
                                on: dialog.chosen[one.id] === true
                                iconName: one.reading ? "loader" : "minus"
                                onClicked: {
                                    var next = Object.assign({}, dialog.chosen)
                                    next[one.id] = !on
                                    dialog.chosen = next
                                }
                                Rectangle {
                                    visible: parent.index > 0
                                    x: Theme.space2
                                    width: parent.width - 2 * x
                                    height: Theme.hairline
                                    color: Theme.divider
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    footer: GlassDialog.Footer {
        StyledButton {
            text: qsTr("Cancel")
            onClicked: dialog.close()
        }
        StyledButton {
            primary: true
            iconName: "download"
            enabled: dialog.going.length > 0
            text: dialog.going.length > 0 ? qsTr("Install on %n console(s)", "", dialog.going.length) : qsTr("Install")
            onClicked: {
                shelf.installOn(dialog.key, dialog.going)
                dialog.close()
            }
        }
    }
}
