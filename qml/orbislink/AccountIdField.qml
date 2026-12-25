// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The PSN Account ID field, with the conversion in view.
//
// The value is accepted in whatever form it comes (hexadecimal, decimal or
// base64), and the other two are shown below: whoever has the ID in front
// of them confirms at a glance that it is the same number, instead of
// having to take it on trust.
//
// The byte order has a switch, and it does NOT touch what is typed: it
// reads the same text another way, and turning it off puts everything back
// as it was. A control that rewrote the field would leave whoever touched
// it to see what it did with another Account ID and without their own.
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

ColumnLayout {
    id: root

    // What the console needs. Empty while what is typed does not give a
    // valid Account ID.
    readonly property string base64: forms.valid ? forms.base64 : ""
    readonly property bool ok: forms.valid === true
    property alias text: field.text
    property var forms: ({ valid: false })
    // Folded: under the field only how it was read (or why it cannot be),
    // and the table with the byte-order switch behind "Details".
    property bool foldable: false
    property bool expanded: false
    readonly property bool typed: field.text.trim().length > 0
    readonly property string readAs: forms.format === "base64" ? qsTr("Read as base64")
                                   : forms.format === "decimal" ? qsTr("Read as decimal")
                                   : qsTr("Read as hexadecimal")

    spacing: Theme.space2

    function reload() {
        if (typeof stream === "undefined" || !stream) {
            forms = ({ valid: false })
            return
        }
        forms = inverse.checked ? stream.accountIdReversed(field.text)
                                 : stream.accountIdForms(field.text)
    }

    StyledField {
        id: field
        Layout.fillWidth: true
        placeholderText: qsTr("hexadecimal, decimal or base64")
        font.family: Theme.fontMono
        onTextChanged: {
            // A new ID always starts with the normal reading: keeping the
            // switch on from a previous attempt would be a silent
            // trap.
            inverse.checked = false
            root.expanded = false
            root.reload()
        }
    }

    // Folded: one line, and the way to the table.
    RowLayout {
        Layout.fillWidth: true
        visible: root.foldable && root.typed
        spacing: Theme.space2
        Icon {
            Layout.alignment: Qt.AlignVCenter
            name: root.ok ? "check-circle" : "circle-x"
            size: Theme.iconInline
            color: root.ok ? Theme.ok : Theme.error
        }
        Text {
            textFormat: Text.PlainText
            Layout.fillWidth: true
            Layout.alignment: Qt.AlignVCenter
            wrapMode: Text.WordWrap
            text: root.ok ? root.readAs : (root.forms.error ? root.forms.error : "")
            color: root.ok ? Theme.textSecondary : Theme.errorText
            font: Theme.typeCaption
        }
        StyledButton {
            Layout.alignment: Qt.AlignVCenter
            visible: root.ok
            chip: true
            subtle: true
            opensMenu: !root.expanded
            text: root.expanded ? qsTr("Hide details") : qsTr("Details")
            onClicked: root.expanded = !root.expanded
        }
    }

    // The conversion box, a well under the field. It only appears once
    // something is typed: a help panel that is permanently empty is noise.
    Rectangle {
        Layout.fillWidth: true
        visible: root.typed && (!root.foldable || (root.expanded && root.ok))
        color: Theme.surfaceSunken
        border.color: root.ok ? Theme.strokeSubtle : Theme.error
        border.width: Theme.hairline
        radius: Theme.radiusRow
        implicitHeight: content.implicitHeight + 2 * Theme.space3

        Behavior on border.color { ColorAnimation { duration: Theme.fast } }

        ColumnLayout {
            id: content
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            anchors.leftMargin: Theme.rowPadding
            anchors.rightMargin: Theme.rowPadding
            spacing: Theme.space2

            // When it does not work, say why instead of leaving the box empty.
            Text {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                visible: !root.ok
                wrapMode: Text.WordWrap
                text: root.forms.error ? root.forms.error : ""
                color: Theme.errorText
                font.pixelSize: Theme.typeCaption.pixelSize
            }

            Eyebrow {
                Layout.fillWidth: true
                visible: root.ok && !root.foldable
                text: root.readAs
            }

            Repeater {
                model: root.ok ? [
                    { tag: qsTr("Base64 — what the console receives"), value: root.forms.base64, highlight: true },
                    { tag: qsTr("Hexadecimal"), value: root.forms.hex, highlight: false },
                    { tag: qsTr("Decimal"), value: root.forms.decimal, highlight: false }
                ] : []

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 8
                    Text {
                        textFormat: Text.PlainText
                        Layout.preferredWidth: 180
                        text: modelData.tag
                        color: Theme.textSecondary
                        font.pixelSize: Theme.typeCaption.pixelSize
                        wrapMode: Text.WordWrap
                    }
                    // Selectable: the converted value is only useful if it
                    // can be copied elsewhere.
                    TextInput {
                        Layout.fillWidth: true
                        text: modelData.value
                        readOnly: true
                        selectByMouse: true
                        color: modelData.highlight ? Theme.accentText : Theme.textPrimary
                        font.pixelSize: Theme.typeCaption.pixelSize
                        font.family: Theme.fontMono
                        font.weight: modelData.highlight ? Font.DemiBold : Font.Normal
                    }
                }
            }

            Rectangle {
                Layout.fillWidth: true
                Layout.topMargin: Theme.space1
                visible: root.ok
                height: Theme.hairline
                color: Theme.divider
            }

            // The emergency hatch, and only that: some tools show the eight
            // raw bytes instead of the number, and then the hexadecimal
            // appears in reverse order.
            StyledCheck {
                id: inverse
                visible: root.ok
                text: qsTr("The bytes are in the opposite order")
                labelColor: Theme.textSecondary
                font.pixelSize: Theme.typeCaption.pixelSize
                onCheckedChanged: root.reload()
            }

            Text {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                visible: root.ok
                wrapMode: Text.WordWrap
                text: inverse.checked
                    ? qsTr("Reading the ID backwards. Turn this off if the lines above no longer "
                           + "match what the console shows.")
                    : qsTr("Only turn this on if the lines above do not match what you saw on "
                           + "the console. What you typed is not changed.")
                color: inverse.checked ? Theme.warnText
                                       : Theme.textSecondary
                font.pixelSize: Theme.typeCaption.pixelSize
            }
        }
    }
}
