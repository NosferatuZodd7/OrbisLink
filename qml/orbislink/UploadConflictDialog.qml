// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Files dropped for FTP whose name is already taken in the upload folder
// (on the console, or by an upload still in the queue). One at a time, as
// FileZilla does: overwrite it, send it under another name, or skip it —
// and, when there are several, do the same for the rest.
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic
import QtQuick.Layouts

GlassDialog {
    id: dialog
    warns: true

    // What came from app.uploadConflicts, and the answers so far.
    property var conflicts: []
    property var decisions: []
    property int current: 0
    property string whose: "" // the console they go to, when it is not the one in use
    readonly property var item: conflicts.length > current ? conflicts[current] : null
    readonly property int remaining: conflicts.length - current - 1

    function begin(list, otherConsole) {
        conflicts = list
        whose = otherConsole
        decisions = []
        current = 0
        applyAll.checked = false
        loadName()
        open()
    }

    function loadName() {
        if (item)
            nameInput.text = item.suggestion
    }

    // Records the answer for the file on screen (and, with "the same for the
    // rest", for all the others); when there is nothing left, closes.
    function answer(action) {
        if (current >= conflicts.length) // pressed again as it closes
            return
        var chosen = decisions.slice()
        var last = applyAll.checked ? conflicts.length : current + 1
        for (var i = current; i < last; ++i) {
            var entry = conflicts[i]
            chosen.push({
                index: entry.index,
                action: action,
                // Each file keeps its own free name when renaming them all.
                name: i === current ? nameInput.text.trim() : entry.suggestion
            })
        }
        decisions = chosen
        current = last
        if (current >= conflicts.length)
            close()
        else
            loadName()
    }

    // Sends what was answered. Closed with the ✕ or Esc before the end, the files still without an answer are skipped.
    onClosed: {
        var chosen = decisions.slice()
        for (var i = current; i < conflicts.length; ++i)
            chosen.push({ index: conflicts[i].index, action: "skip", name: "" })
        app.resolveUploadConflicts(chosen)
    }

    size: "small"
    closePolicy: Popup.CloseOnEscape
    eyebrow: qsTr("Upload over FTP")
    title: qsTr("The file already exists")

    contentItem: GlassDialog.Body {
        spacing: Theme.space3

        // The file, and the two copies side by side: what is on the console
        // and what would replace it, on a card.
        Plate {
            Layout.fillWidth: true
            implicitHeight: fileColumn.implicitHeight + 2 * padding

            ColumnLayout {
                id: fileColumn
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: parent.top
                anchors.margins: parent.padding
                spacing: Theme.space2

                RowLayout {
                    Layout.fillWidth: true
                    spacing: Theme.space3

                    Rectangle {
                        Layout.alignment: Qt.AlignVCenter
                        implicitWidth: Theme.space10
                        implicitHeight: Theme.space10
                        radius: Theme.corner(width)
                        color: Theme.warnFill
                        Icon {
                            anchors.centerIn: parent
                            name: "file"
                            size: Theme.iconNav
                            color: Theme.warn
                        }
                    }

                    ColumnLayout {
                        Layout.fillWidth: true
                        Layout.alignment: Qt.AlignVCenter
                        spacing: Theme.space1
                        Text {
                            textFormat: Text.PlainText
                            Layout.fillWidth: true
                            text: dialog.item ? dialog.item.name : ""
                            color: Theme.textPrimary
                            font: Theme.typeMono
                            wrapMode: Text.WrapAnywhere
                        }
                        ElideText {
                            visible: dialog.whose.length > 0
                            Layout.fillWidth: true
                            text: dialog.whose
                            color: Theme.textPrimary
                            font: Theme.typeCaption
                        }
                        Text {
                            textFormat: Text.PlainText
                            visible: dialog.conflicts.length > 1
                            text: qsTr("File %1 of %2").arg(dialog.current + 1).arg(dialog.conflicts.length)
                            color: Theme.textSecondary
                            font: Theme.typeCaption
                        }
                    }
                }

                EngravedRule { Layout.fillWidth: true }

                RowLayout {
                    Layout.fillWidth: true
                    spacing: Theme.space4
                    Column {
                        Layout.fillWidth: true
                        Layout.preferredWidth: 1
                        spacing: Theme.space1
                        Eyebrow { text: qsTr("On the console") }
                        Text {
                            textFormat: Text.PlainText
                            text: dialog.item ? dialog.item.remoteSize : ""
                            color: Theme.textPrimary
                            font: Theme.typeMono
                        }
                    }
                    Rectangle {
                        implicitWidth: Theme.hairline
                        Layout.fillHeight: true
                        color: Theme.divider
                    }
                    Column {
                        Layout.fillWidth: true
                        Layout.preferredWidth: 1
                        spacing: Theme.space1
                        Eyebrow { text: qsTr("This PC") }
                        Text {
                            textFormat: Text.PlainText
                            text: dialog.item ? dialog.item.localSize : ""
                            color: Theme.textPrimary
                            font: Theme.typeMono
                        }
                    }
                }
            }
        }

        // The name to use when sending it as a new file.
        ColumnLayout {
            Layout.fillWidth: true
            spacing: Theme.space2
            Eyebrow {
                text: qsTr("New name, to keep both")
            }
            StyledField {
                id: nameInput
                Layout.fillWidth: true
                mono: true
                onAccepted: if (text.trim().length > 0) dialog.answer("rename")
            }
        }

        Text {
            textFormat: Text.PlainText
            visible: dialog.item !== null && dialog.item !== undefined && dialog.item.canReplace === false
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            color: Theme.textSecondary
            font: Theme.typeCaption
            text: qsTr("A game image where ShadowMountPlus looks is never written over: it may be mounted. "
                       + "Keep both, or delete the one on the console first.")
        }

        StyledCheck {
            id: applyAll
            visible: dialog.remaining > 0
            Layout.fillWidth: true
            text: qsTr("Do the same for the other %n file(s)", "", dialog.remaining)
        }
    }

    footer: GlassDialog.Footer {
        leading: StyledButton {
            text: qsTr("Skip")
            subtle: true
            onClicked: dialog.answer("skip")
        }
        StyledButton {
            text: qsTr("Keep both")
            iconName: "copy"
            enabled: nameInput.text.trim().length > 0
            onClicked: dialog.answer("rename")
        }
        StyledButton {
            visible: !dialog.item || dialog.item.canReplace !== false
            text: qsTr("Replace")
            primary: true
            onClicked: dialog.answer("overwrite")
        }
    }
}
