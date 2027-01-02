// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The pieces NOVA's page is made of (NovaView.qml, NovaConsole.qml), used by name: NovaParts.Card, .Heading, .Small.
import QtQuick
import QtQuick.Layouts

QtObject {
    component Card: Plate {
        default property alias content: inner.data
        property alias spacing: inner.spacing
        implicitHeight: inner.implicitHeight + 2 * padding
        ColumnLayout {
            id: inner
            anchors.fill: parent
            anchors.margins: parent.padding
            spacing: Theme.space3
        }
    }
    component Heading: Text {
        textFormat: Text.PlainText
        Layout.fillWidth: true
        color: Theme.textPrimary
        font: Theme.typeCardTitle
        wrapMode: Text.WordWrap
        Accessible.role: Accessible.Heading
        Accessible.name: text
    }
    component Small: Text {
        Layout.fillWidth: true
        color: Theme.textSecondary
        font: Theme.typeCaption
        wrapMode: Text.WordWrap
        textFormat: Text.PlainText
    }
}
