// SPDX-License-Identifier: AGPL-3.0-or-later
//
// A job of the transfers pane, of any kind (a queued package, a PS1/PS2
// conversion, a store install, a console library job), as one list row:
// its picture with the step in its corner (StageLoader), the name over one
// line of state, and its actions (the children: chip buttons) on the right.
// Under the text column, while it goes: a ProgressTrack (no knob) with the
// percentage in mono, or one for each step of a conversion, side by side;
// then the speed in mono and the time left in words;
// then its facts in mono and its notes (a warning, a note, what came of
// it), each on a line of its own that wraps inside the row.
//
//   JobCard {
//       title: "Jogo de Exemplo"; meta: qsTr("Installing")
//       progress: 0.42; valueText: "42 %"; speed: "511 KB/s"; eta: "12 s"
//       StyledButton { chip: true; subtle: true; text: qsTr("Cancel") }
//   }
import QtQuick
import QtQuick.Layouts

ColumnLayout {
    id: card

    property string title: ""
    property string meta: ""
    // The state line's tone: "ok", "error", "warn" or "" (secondary).
    property string tone: ""
    // Facts in mono: its ID, kind, size.
    property string facts: ""
    // The picture: a cover, or an icon standing in; the step in its corner.
    property string picture: ""
    property string icon: "package"
    property string stage: ""
    property real percent: 0
    property bool waiting: false
    // How far it has gone, 0 to 1; below 0 there is no track.
    property real progress: -1
    property string valueText: ""
    property color fill: Theme.progressFill
    property string speed: ""
    property string eta: ""
    // A conversion's steps, each with its bar in place of the one track: [{ label, percent, tone, state: "done", "current",
    // "error", "stopped" or "todo" }].
    property var steps: []
    // Several files on their way at the same time: [{ name, percent }].
    property var files: []
    property string warning: ""
    property string note: ""
    property string message: ""
    property bool messageError: false
    default property alias actions: row.actions

    readonly property int textColumn: Theme.rowPadding + Theme.space10 + Theme.space3

    spacing: 0

    ListRow {
        id: row
        Layout.fillWidth: true
        title: card.title
        meta: card.meta
        metaColor: card.tone === "ok" ? Theme.okText : card.tone === "error" ? Theme.errorText
                 : card.tone === "warn" ? Theme.warnText : Theme.textSecondary
        // Rows of the pane are not picked: a click does nothing of its own.
        activeFocusOnTab: false
        interactive: false
        leading: Rectangle {
            width: Theme.space10
            height: Theme.space10
            radius: Theme.radiusRow
            color: Theme.surfaceSunken
            border.width: Theme.hairline
            border.color: Theme.strokeSubtle
            CoverArt {
                id: cover
                anchors.fill: parent
                visible: ready
                crop: true
                edge: false
                radius: parent.radius
                picture: card.picture
            }
            Icon {
                anchors.centerIn: parent
                visible: !cover.visible
                name: card.icon
                size: Theme.iconNav
                color: Theme.textSecondary
            }
            // The step, on a disc of the pane's surface so it reads over any cover.
            Rectangle {
                visible: card.stage.length > 0 && !badge.needless
                anchors.fill: badge
                anchors.margins: -Theme.focusGap
                radius: Theme.corner(width)
                color: Theme.surfaceRaised
            }
            StageLoader {
                id: badge
                visible: card.stage.length > 0
                stage: card.stage
                percent: card.percent
                waiting: card.waiting
                width: Theme.space5
                height: Theme.space5
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                anchors.rightMargin: -Theme.space1
                anchors.bottomMargin: -Theme.space1
            }
        }
    }

    // The steps asked for, side by side, each with its bar: the one under way says how far it is. From under the picture on:
    // beside it, in the narrow pane, a name and its percentage do not fit.
    RowLayout {
        Layout.fillWidth: true
        Layout.leftMargin: Theme.rowPadding
        Layout.rightMargin: Theme.rowPadding
        Layout.topMargin: Theme.space1
        Layout.bottomMargin: details.visible ? Theme.space2 : Theme.space3
        visible: card.steps.length > 0
        spacing: Theme.space2
        Repeater {
            model: card.steps.length // not the list: told several times a second, each bar would be made anew
            ColumnLayout {
                id: stepBar
                required property int index
                readonly property var step: card.steps[index] || ({ label: "", percent: 0, tone: Theme.textSecondary, state: "todo" })
                readonly property bool current: step.state === "current"
                Layout.fillWidth: true
                Layout.preferredWidth: 1
                spacing: Theme.space1
                ProgressTrack {
                    Layout.fillWidth: true
                    value: stepBar.step.percent / 100
                    fill: stepBar.step.tone
                    Accessible.name: stepBar.step.label + (stepBar.step.state === "stopped" ? "" : " · " + Math.floor(stepBar.step.percent) + "%")
                }
                RowLayout {
                    Layout.fillWidth: true
                    spacing: Theme.space1
                    ElideText {
                        Layout.fillWidth: true
                        text: stepBar.step.label
                        color: stepBar.step.state === "error" ? Theme.errorText : stepBar.current ? Theme.textPrimary
                             : stepBar.step.state === "todo" ? Theme.textTertiary : Theme.textSecondary
                        font: Theme.typeCaption
                    }
                    // Of its own: where there is no room for both, the name is the one cut.
                    Text {
                        textFormat: Text.PlainText
                        visible: stepBar.current && stepBar.step.percent > 0 && stepBar.step.percent < 100
                        text: Math.floor(stepBar.step.percent) + "%"
                        color: Theme.textPrimary
                        font: Theme.typeCaption
                    }
                }
            }
        }
    }

    ColumnLayout {
        id: details
        Layout.fillWidth: true
        Layout.leftMargin: card.steps.length > 0 ? Theme.rowPadding : card.textColumn
        Layout.rightMargin: Theme.rowPadding
        Layout.bottomMargin: Theme.space3
        // From the data, not the children's visibility (hidden with it).
        visible: card.progress >= 0 || card.speed.length > 0 || card.eta.length > 0
                 || card.facts.length > 0 || card.warning.length > 0 || card.note.length > 0
                 || card.message.length > 0
        spacing: Theme.space1

        ProgressTrack {
            id: track
            Layout.fillWidth: true
            visible: card.progress >= 0
            value: card.progress
            valueText: card.valueText
            fill: card.fill
        }

        // Several files on their way: how far each is.
        Repeater {
            model: card.files.length // not the list: told five times a second, each line would be made anew
            FileProgressLine { file: card.files[index] || { name: "", percent: 0 } }
        }

        // How fast (a live number, in mono) and how long is left (words).
        RowLayout {
            id: pace
            Layout.fillWidth: true
            visible: card.speed.length > 0 || card.eta.length > 0
            spacing: Theme.space2
            Text {
                textFormat: Text.PlainText
                visible: card.speed.length > 0
                text: card.speed
                color: Theme.textSecondary
                font: Theme.typeMonoSmall
            }
            ElideText {
                Layout.fillWidth: true
                visible: card.eta.length > 0
                text: qsTr("about %1 left").arg(card.eta)
                color: Theme.textSecondary
                font: Theme.typeCaption
            }
        }

        ElideText {
            id: factsLine
            Layout.fillWidth: true
            visible: card.facts.length > 0
            text: card.facts
            color: Theme.textSecondary
            font: Theme.typeMonoSmall
        }

        NoteLine {
            id: warningLine
            text: card.warning
            iconName: "warning"
            color: Theme.warnText
        }
        NoteLine {
            id: noteLine
            text: card.note
            iconName: "info"
            color: Theme.textSecondary
        }
        NoteLine {
            id: messageLine
            text: card.message
            iconName: card.messageError ? "alert" : ""
            color: card.messageError ? Theme.errorText : Theme.textSecondary
        }
    }

    // A line of notes: its icon on the first line, the words wrapping beside it.
    component NoteLine: RowLayout {
        property alias text: noteText.text
        property string iconName: ""
        property color color: Theme.textSecondary
        Layout.fillWidth: true
        visible: text.length > 0
        spacing: Theme.space2
        Icon {
            Layout.alignment: Qt.AlignTop
            Layout.topMargin: Math.round((Theme.lineCaption - Theme.iconInline) / 2)
            visible: parent.iconName.length > 0
            name: parent.iconName
            size: Theme.iconInline
            color: parent.color
        }
        Text {
            id: noteText
            textFormat: Text.PlainText
            Layout.fillWidth: true
            color: parent.color
            font: Theme.typeCaption
            lineHeightMode: Text.FixedHeight
            lineHeight: Theme.lineCaption
            wrapMode: Text.Wrap
        }
    }
}
