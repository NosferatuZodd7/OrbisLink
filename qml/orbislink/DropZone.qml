// SPDX-License-Identifier: AGPL-3.0-or-later
//
// One of the two options of the overlay. It has no DropArea of its own: the
// drag is received by the window's single DropArea, which decides from the
// cursor position which zone is being pointed at (see DropOverlay.qml).
//
// A big target: a sunken well with a solid edge (QML draws no dashes), the
// mode's icon on a disc, its name and one line on what it does. Pointed at,
// it takes the selection fill and edge; when the mode cannot be used it says
// why, in the error colour.
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

Item {
    id: zone
    property string title: ""
    property string subtitle: ""
    // Name of the icon (Icons.js).
    property string glyph: ""
    property bool enabledZone: true
    property bool highlighted: false
    property string disabledReason: ""
    // A low window: a smaller disc.
    property bool low: false

    // The height what is written takes, and the most of it in the row: every
    // zone starts at the same height, however many lines each takes.
    readonly property real contentHeight: content.implicitHeight
    implicitHeight: contentHeight + 2 * Theme.space3
    property real rowContentHeight: contentHeight
    readonly property alias contentTop: content.y

    readonly property bool active: highlighted && enabledZone

    Accessible.role: Accessible.StaticText
    Accessible.name: title

    Rectangle {
        id: target
        anchors.fill: parent
        radius: Theme.radiusCard
        color: zone.active ? Theme.selectionFill : Theme.surfaceSunken
        border.width: zone.active ? 2 * Theme.hairline : Theme.hairline
        border.color: zone.active ? Theme.selectionEdge
                    : zone.highlighted ? Theme.error : Theme.strokeControl
        Behavior on color { ColorAnimation { duration: Theme.fast } }
        Behavior on border.color { ColorAnimation { duration: Theme.fast } }

        ColumnLayout {
            id: content
            x: Theme.space6
            y: Math.round((parent.height - zone.rowContentHeight) / 2)
            width: parent.width - 2 * Theme.space6
            spacing: Theme.space2

            Rectangle {
                Layout.alignment: Qt.AlignHCenter
                Layout.bottomMargin: Theme.space2
                implicitWidth: Theme.space12 + (zone.low ? 0 : Theme.space4)
                implicitHeight: implicitWidth
                radius: Theme.corner(width)
                color: zone.active ? Theme.buttonPrimaryFill : Theme.tagFill
                Behavior on color { ColorAnimation { duration: Theme.fast } }
                Icon {
                    anchors.centerIn: parent
                    name: zone.glyph
                    size: Theme.iconEmpty
                    color: !zone.enabledZone ? Theme.textDisabled
                         : zone.active ? Theme.buttonPrimaryText : Theme.textPrimary
                }
            }
            Text {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.WordWrap
                text: zone.title
                color: zone.enabledZone ? Theme.textPrimary : Theme.textSecondary
                font: Theme.typeHeading
            }
            Text {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.WordWrap
                text: zone.enabledZone ? zone.subtitle : zone.disabledReason
                color: zone.enabledZone ? Theme.textSecondary : Theme.errorText
                font: Theme.typeBody
                lineHeightMode: Text.FixedHeight
                lineHeight: Theme.lineBody
            }
        }
    }
}
