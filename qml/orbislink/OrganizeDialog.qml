// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The packages of a folder of this PC put in order, as PS4 PKG Tool does:
// each renamed from what it says about itself, numbered in the order they
// install, a folder per game. What would change is shown first; nothing is
// renamed until "Organise". File names are shown in mono, as the paths
// they are.
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic
import QtQuick.Layouts

GlassDialog {
    id: dialog
    size: "large"
    height: Math.min(Theme.dialogMaxHeight, parent ? parent.height - 2 * Theme.space6 : Theme.dialogMaxHeight)
    eyebrow: dialog.folderName
    title: qsTr("Organise packages")
    closePolicy: shelf.organizing ? Popup.NoAutoClose : Popup.CloseOnEscape

    property string folderName: ""
    property var steps: []
    property int changes: 0
    property int duplicates: 0
    property bool planned: false
    property int done: 0
    property int total: 0
    readonly property var presets: shelf.organizePatterns()
    // The pattern: one of the presets, or one typed.
    property string pattern: presets.length > 0 ? presets[0] : ""

    function begin(name) {
        folderName = name
        steps = []
        planned = false
        done = 0
        total = 0
        open()
        plan()
    }
    function plan() {
        planned = false
        shelf.planOrganize(pattern, orderCheck.checked, folderCheck.checked)
    }

    // Typing: wait for a pause before reading the packages again.
    Timer {
        id: replan
        interval: 400
        onTriggered: dialog.plan()
    }

    Connections {
        target: shelf
        function onOrganizePlanned(steps, changes, duplicates) {
            if (!dialog.visible)
                return
            dialog.steps = steps
            dialog.changes = changes
            dialog.duplicates = duplicates
            dialog.planned = true
        }
        function onOrganizeProgress(done, total) {
            dialog.done = done
            dialog.total = total
        }
        function onOrganizeFinished(moved, failed) {
            if (dialog.visible)
                dialog.close()
        }
    }

    contentItem: GlassDialog.Body {
        spacing: Theme.space4

        Text {
            Layout.fillWidth: true
            text: qsTr("The .pkg files in %1 and its folders, renamed from what each package says about itself. "
                       + "Nothing changes until you press Organise.").arg(dialog.folderName)
            textFormat: Text.PlainText
            color: Theme.textSecondary
            font: Theme.typeBody
            lineHeightMode: Text.FixedHeight
            lineHeight: Theme.lineBody
            wrapMode: Text.WordWrap
        }

        // The name: a preset or one's own, with the placeholders below; the
        // label in its column, the fields in theirs.
        GridLayout {
            Layout.fillWidth: true
            columns: 2
            columnSpacing: Theme.space3
            rowSpacing: Theme.space2
            Text {
                Layout.preferredWidth: Theme.space12
                text: qsTr("Name")
                textFormat: Text.PlainText
                color: Theme.textSecondary
                font: Theme.typeBodyStrong
            }
            StyledCombo {
                id: presetCombo
                Layout.fillWidth: true
                Accessible.name: qsTr("Name")
                model: dialog.presets.concat([qsTr("My own…")])
                onActivated: function (index) {
                    if (index < dialog.presets.length) {
                        dialog.pattern = dialog.presets[index]
                        patternField.text = dialog.pattern
                        dialog.plan()
                    } else {
                        patternField.forceActiveFocus()
                    }
                }
            }
            Item { implicitWidth: 1 }
            StyledField {
                id: patternField
                Layout.fillWidth: true
                mono: true
                Accessible.name: qsTr("My own…")
                text: dialog.pattern
                onTextEdited: {
                    dialog.pattern = text
                    var preset = dialog.presets.indexOf(text)
                    presetCombo.currentIndex = preset >= 0 ? preset : dialog.presets.length
                    replan.restart()
                }
            }
            Item { implicitWidth: 1 }
            Text {
                Layout.fillWidth: true
                Layout.leftMargin: Theme.space4
                text: "{TITLE}  {TITLE_ID}  {VERSION}  {CATEGORY}  {REGION}  {CONTENT_ID}  {FIRMWARE}  {TYPE}"
                textFormat: Text.PlainText
                color: Theme.textSecondary
                font: Theme.typeMonoSmall
                wrapMode: Text.WrapAnywhere
            }
        }

        ColumnLayout {
            Layout.fillWidth: true
            spacing: Theme.space1
            StyledCheck {
                id: orderCheck
                Layout.fillWidth: true
                text: qsTr("Number them in install order: 00 the game, 01 its update, 02 its add-ons")
                onToggled: dialog.plan()
            }
            StyledCheck {
                id: folderCheck
                Layout.fillWidth: true
                text: qsTr("A folder per game: “Title (TITLE ID)”")
                onToggled: dialog.plan()
            }
        }

        // What happens to each package.
        Rectangle {
            Layout.fillWidth: true
            Layout.fillHeight: true
            // Three packages at least: in a low window the rest scrolls with it.
            Layout.preferredHeight: 3 * Theme.rowHeightTwoLine
            radius: Theme.radiusRow
            color: Theme.surfaceSunken
            border.width: Theme.hairline
            border.color: Theme.strokeSubtle
            clip: true

            ListView {
                id: stepList
                anchors.fill: parent
                anchors.margins: Theme.hairline
                model: dialog.steps
                spacing: 0
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
                delegate: Item {
                    id: stepRow
                    required property var modelData
                    required property int index
                    width: stepList.width
                    height: Theme.rowHeightTwoLine
                    // A divider between packages.
                    EngravedRule {
                        visible: stepRow.index < stepList.count - 1
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.leftMargin: Theme.rowPadding
                        anchors.bottom: parent.bottom
                    }
                    Column {
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.leftMargin: Theme.rowPadding
                        anchors.rightMargin: Theme.rowPadding
                        anchors.verticalCenter: parent.verticalCenter
                        spacing: Theme.space1
                        ElideText {
                            width: parent.width
                            text: stepRow.modelData.from
                            textFormat: Text.PlainText
                            color: Theme.textSecondary
                            font: Theme.typeMonoSmall
                            elide: Text.ElideMiddle
                        }
                        ElideText {
                            width: parent.width
                            readonly property bool renamed: stepRow.modelData.changes && !stepRow.modelData.duplicate
                            text: stepRow.modelData.duplicate
                                  ? qsTr("The same package as %1 — left as it is").arg(stepRow.modelData.sameAs)
                                  : stepRow.modelData.changes ? "→ " + stepRow.modelData.to
                                  : qsTr("Already named this way")
                            textFormat: Text.PlainText
                            color: stepRow.modelData.duplicate ? Theme.warnText
                                   : stepRow.modelData.changes ? Theme.textPrimary : Theme.textSecondary
                            font: renamed ? Theme.typeMono : Theme.typeCaption
                            elide: Text.ElideMiddle
                        }
                    }
                }
            }
            Text {
                anchors.centerIn: parent
                visible: dialog.planned && dialog.steps.length === 0
                text: qsTr("No packages in this folder.")
                textFormat: Text.PlainText
                color: Theme.textSecondary
                font: Theme.typeBody
            }
            Column {
                anchors.fill: parent
                anchors.margins: Theme.space2
                visible: !dialog.planned
                spacing: Theme.space1
                Repeater {
                    model: parent.visible ? 7 : 0
                    SkeletonRow {
                        required property int index
                        width: parent.width
                        compact: true
                        delay: index * 60
                    }
                }
            }
        }
    }

    footer: GlassDialog.Footer {
        leading: Text {
            text: shelf.organizing && dialog.total > 0
                  ? qsTr("Renaming %1 of %2…").arg(dialog.done).arg(dialog.total)
                  : !dialog.planned ? qsTr("Reading the packages…")
                  : (qsTr("%n to rename", "", dialog.changes)
                     + (dialog.duplicates > 0 ? "  ·  " + qsTr("%n copies", "", dialog.duplicates) : ""))
            textFormat: Text.PlainText
            color: Theme.textSecondary
            font: Theme.typeCaption
            wrapMode: Text.WordWrap
            Layout.fillWidth: true
        }
        StyledButton {
            text: qsTr("Cancel")
            enabled: !shelf.organizing
            onClicked: dialog.close()
        }
        StyledButton {
            text: qsTr("Organise")
            iconName: "list-ordered"
            primary: true
            enabled: dialog.planned && dialog.changes > 0 && !shelf.organizing
            onClicked: shelf.applyOrganize()
        }
    }
}
