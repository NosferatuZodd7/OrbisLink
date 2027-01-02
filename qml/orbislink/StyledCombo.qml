// SPDX-License-Identifier: AGPL-3.0-or-later
//
// A drop-down list: the field's 36 px pill with a chevron; its list floats
// as a menu does (overlay surface, 36 px rows).
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic

ComboBox {
    id: control
    implicitHeight: Theme.controlHeight
    font: Theme.typeBody
    Accessible.name: displayText

    HoverHandler {
        cursorShape: control.enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
    }

    background: Rectangle {
        radius: Theme.corner(height)
        color: control.hovered && control.enabled ? Theme.hoverFill : "transparent"
        border.width: control.popup.visible ? 2 * Theme.hairline : Theme.hairline
        border.color: !control.enabled ? Theme.strokeSubtle
                    : control.popup.visible ? Theme.accent : Theme.strokeControl
        FocusRing {
            visible: control.visualFocus
        }
    }
    contentItem: Text {
        leftPadding: Theme.space4
        rightPadding: Theme.space4 + Theme.iconControl + Theme.space2
        text: control.displayText
        // Choices can be console-supplied paths: never markup that could fetch.
        textFormat: Text.PlainText
        color: control.enabled ? Theme.textPrimary : Theme.textDisabled
        font: control.font
        elide: Text.ElideRight
        verticalAlignment: Text.AlignVCenter
    }
    indicator: Icon {
        x: control.width - width - Theme.space3
        y: Math.round((control.height - height) / 2)
        name: "chevron-down"
        size: Theme.iconControl
        color: control.enabled ? Theme.textSecondary : Theme.textDisabled
    }
    delegate: ItemDelegate {
        id: row
        width: control.width - 2 * Theme.space1
        x: Theme.space1
        implicitHeight: Theme.menuRowHeight
        contentItem: Text {
            leftPadding: Theme.space3
            text: modelData
            textFormat: Text.PlainText
            color: Theme.textPrimary
            font: control.currentIndex === index ? Theme.typeBodyStrong : Theme.typeBody
            elide: Text.ElideRight
            verticalAlignment: Text.AlignVCenter
        }
        background: Rectangle {
            radius: Theme.radiusRow
            color: row.highlighted ? Theme.hoverFill : "transparent"
        }
        highlighted: control.highlightedIndex === index
    }
    popup: Popup {
        y: control.height + Theme.space1
        width: control.width
        implicitHeight: Math.min(contentItem.implicitHeight + 2 * Theme.space1, 320)
        padding: Theme.space1
        background: Plate {
            level: "overlay"
            radius: Theme.around(Theme.radiusRow, Theme.space1)
        }
        contentItem: ListView {
            clip: true
            implicitHeight: contentHeight
            model: control.popup.visible ? control.delegateModel : null
            currentIndex: control.highlightedIndex
            ScrollIndicator.vertical: ScrollIndicator { }
        }
    }
}
