// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Only for scripts/screenshots.sh, never built into the app: the shared
// components, one of each, drawn from the theme's tokens, over the window
// (the driver's scene "components"). The capture shows every theme's
// controls side by side, so sizes, radii and colours can be checked in one
// picture: buttons 28 / 36 / 44, fields and combos 36, tags 24, segments
// 28, one icon stroke, the surfaces and their shadows, the type ramp, and a
// narrow card whose buttons wrap and elide instead of overflowing.
// Example text only.
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

Rectangle {
    id: sheet
    anchors.fill: parent
    z: 1000
    color: Theme.backdropBase

    GlassBackground { anchors.fill: parent }

    Plate {
        level: "content"
        anchors.fill: parent
        anchors.margins: Theme.paneGap

        // Clipped at the pane's edge, not at the content's: the overlay
        // shadows in the right column have room to show.
        Flickable {
            id: sheetFlick
            anchors.fill: parent
            anchors.margins: Theme.space2
            leftMargin: Theme.pagePadding - Theme.space2
            rightMargin: Theme.pagePadding - Theme.space2
            topMargin: Theme.pagePadding - Theme.space2
            bottomMargin: Theme.pagePadding - Theme.space2
            contentHeight: columns.implicitHeight
            clip: true

            RowLayout {
                id: columns
                width: sheetFlick.width - sheetFlick.leftMargin - sheetFlick.rightMargin
                spacing: Theme.space8

                // ── Left column: controls
                ColumnLayout {
                    Layout.alignment: Qt.AlignTop
                    Layout.preferredWidth: 560
                    spacing: Theme.space3

                    Text { text: "Components"; font: Theme.typeTitle; color: Theme.textPrimary }
                    Text {
                        text: "Theme: " + Theme.name + " · motion " + Theme.motion
                        font: Theme.typeCaption
                        color: Theme.textSecondary
                    }

                    Eyebrow { text: "Buttons: primary, secondary, subtle, danger, danger solid, disabled" }
                    Flow {
                        Layout.fillWidth: true
                        spacing: Theme.space2
                        StyledButton { text: "Install"; primary: true }
                        StyledButton { text: "Add console"; iconName: "plus" }
                        StyledButton { text: "Details"; subtle: true }
                        StyledButton { text: "Uninstall…"; danger: true }
                        StyledButton { text: "Delete"; danger: true; solid: true; iconName: "trash" }
                        StyledButton { text: "Install"; enabled: false }
                    }
                    Eyebrow { text: "Sizes: chip 28, regular 36, large 44, icon only" }
                    RowLayout {
                        // centred on one line, so mixed heights read as sizes, not misalignment
                        spacing: Theme.space2
                        StyledButton { text: "Chip 28"; chip: true; iconName: "play" }
                        StyledButton { text: "Regular 36"; iconName: "play" }
                        StyledButton { text: "Large 44"; large: true; primary: true; iconName: "play" }
                        StyledButton { iconName: "refresh"; ToolTip.text: "Refresh" }
                        StyledToolButton { iconName: "more-horizontal"; ToolTip.text: "More" }
                        StyledToolButton { iconName: "log"; chip: true; ToolTip.text: "Log" }
                        StyledToolButton { iconName: "panel"; active: true; ToolTip.text: "Transfers" }
                    }

                    Eyebrow { text: "Fields and lists" }
                    GridLayout {
                        Layout.fillWidth: true
                        columns: 2
                        columnSpacing: Theme.space3
                        rowSpacing: Theme.space3
                        StyledField { Layout.fillWidth: true; placeholderText: "Name this console" }
                        StyledField { Layout.fillWidth: true; mono: true; text: "192.0.2.24" }
                        StyledField { Layout.fillWidth: true; error: true; mono: true; text: "99999" }
                        StyledField { Layout.fillWidth: true; search: true; text: "emulador" }
                        StyledCombo { Layout.fillWidth: true; model: ["1080p", "720p", "540p"] }
                        InlineField { Layout.fillWidth: true; text: "Sala PS4" }
                    }

                    Eyebrow { text: "Tags, segments, filters, switches, tabs" }
                    Flow {
                        Layout.fillWidth: true
                        spacing: Theme.space2
                        Tag { text: "Neutral" }
                        Tag { text: "Installed"; tone: "ok"; iconName: "check-circle" }
                        Tag { text: "Update available"; tone: "warn"; iconName: "warning" }
                        Tag { text: "Failed"; tone: "error"; iconName: "circle-x" }
                        Tag { text: "Experimental"; tone: "info"; iconName: "info" }
                        Tag { text: "GoldHEN"; tone: "brass" }
                        Tag { text: "PS5" }
                        Tag { text: "3"; mono: true }
                        Tag { text: "In use"; tone: "ok"; solid: true }
                    }
                    Flow {
                        Layout.fillWidth: true
                        spacing: Theme.space3
                        SegmentedControl { model: ["All", "Installed", "Updates"]; currentIndex: 0 }
                        SegmentedControl { model: ["Full", "Reduced", "Off"]; currentIndex: 1 }
                        SegmentedControl {
                            model: [{ icon: "moon", tip: "Graphite" }, { icon: "droplet", tip: "Glass" },
                                    { icon: "sun", tip: "Light" }, { icon: "orbit", tip: "Orbit" }]
                            currentIndex: 3
                        }
                    }
                    Flow {
                        Layout.fillWidth: true
                        spacing: Theme.space2
                        FilterPill { text: "Only games"; chosen: true }
                        FilterPill { text: "Everything"; count: "12" }
                        FilterPill { text: "Filter"; iconName: "filter" }
                    }
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: Theme.space4
                        StyledCheck { text: "Start with Remote Play"; checked: true; Layout.fillWidth: true }
                        StyledCheck { text: "Water light"; checked: false; Layout.fillWidth: true }
                    }
                    TabBar {
                        Layout.fillWidth: true
                        background: Rectangle {
                            color: "transparent"
                            Rectangle {
                                anchors.bottom: parent.bottom
                                width: parent.width
                                height: Theme.hairline
                                color: Theme.divider
                            }
                        }
                        StyledTab { text: "On the console"; width: implicitWidth }
                        StyledTab { text: "Library"; width: implicitWidth }
                    }
                }

                // ── Right column: surfaces, type, icons, fit
                ColumnLayout {
                    Layout.alignment: Qt.AlignTop
                    Layout.fillWidth: true
                    spacing: Theme.space4

                    Eyebrow { text: "Surfaces: raised, selected, sunken, overlay" }
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: Theme.cardGap
                        Repeater {
                            model: ["raised", "selected", "sunken", "overlay"]
                            Plate {
                                Layout.fillWidth: true
                                Layout.preferredHeight: 64
                                level: modelData === "selected" ? "raised" : modelData
                                selected: modelData === "selected"
                                Text {
                                    anchors.left: parent.left
                                    anchors.top: parent.top
                                    anchors.margins: parent.padding
                                    text: modelData
                                    font: Theme.typeBodyStrong
                                    color: Theme.textPrimary
                                }
                            }
                        }
                    }

                    Eyebrow { text: "Type and states" }
                    Plate {
                        Layout.fillWidth: true
                        Layout.preferredHeight: typeColumn.implicitHeight + 2 * padding
                        ColumnLayout {
                            id: typeColumn
                            anchors.fill: parent
                            anchors.margins: parent.padding
                            spacing: Theme.space1
                            Text { text: "PS5"; font: Theme.typeConsoleKind; color: Theme.textPrimary }
                            Text { text: "Quarto PS5"; font: Theme.typeCardTitle; color: Theme.textPrimary }
                            RowLayout {
                                spacing: Theme.space2
                                Text { text: "Body text, 14 px."; font: Theme.typeBody; color: Theme.textPrimary }
                                Text { text: "Secondary"; font: Theme.typeBody; color: Theme.textSecondary }
                                Text { text: "Tertiary"; font: Theme.typeBody; color: Theme.textTertiary }
                                Text { text: "192.0.2.24"; font: Theme.typeMono; color: Theme.textSecondary }
                            }
                            EngravedRule { Layout.fillWidth: true }
                            Flow {
                                Layout.fillWidth: true
                                spacing: Theme.space4
                                Repeater {
                                    model: ["ready", "unregistered", "offline", "standby", "busy"]
                                    Row {
                                        spacing: Theme.space1 + 2
                                        Icon {
                                            anchors.verticalCenter: parent.verticalCenter
                                            name: Theme.stateIcon(modelData)
                                            size: Theme.iconInline
                                            color: Theme.stateTone(modelData)
                                        }
                                        Text {
                                            anchors.verticalCenter: parent.verticalCenter
                                            text: Theme.stateWord(modelData)
                                            font: Theme.typeCaption
                                            color: Theme.stateText(modelData)
                                        }
                                    }
                                }
                            }
                        }
                    }

                    Eyebrow { text: "Icons: 14 inline, 16 control, 18 nav, one stroke" }
                    Flow {
                        Layout.fillWidth: true
                        spacing: Theme.space3
                        Repeater {
                            model: ["check-circle", "warning", "circle-x", "info", "unlock", "orbit", "droplet", "chart"]
                            Row {
                                spacing: Theme.space1
                                Icon { anchors.verticalCenter: parent.verticalCenter; name: modelData; size: Theme.iconInline; color: Theme.textSecondary }
                                Icon { anchors.verticalCenter: parent.verticalCenter; name: modelData; size: Theme.iconControl; color: Theme.textSecondary }
                                Icon { anchors.verticalCenter: parent.verticalCenter; name: modelData; size: Theme.iconNav; color: Theme.textPrimary }
                            }
                        }
                    }

                    Eyebrow { text: "Fit: a narrow card wraps its buttons; a long label elides" }
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: Theme.cardGap
                        Plate {
                            id: narrow
                            Layout.preferredWidth: 232
                            Layout.preferredHeight: fitColumn.implicitHeight + 2 * padding
                            Layout.alignment: Qt.AlignTop
                            ColumnLayout {
                                id: fitColumn
                                anchors.fill: parent
                                anchors.margins: parent.padding
                                spacing: Theme.space2
                                ElideText { Layout.fillWidth: true; text: "Consola da Sala de Exemplo"; font: Theme.typeCardTitle }
                                Flow {
                                    Layout.fillWidth: true
                                    spacing: Theme.space2
                                    StyledButton { text: "Remote Play"; chip: true; primary: true; iconName: "play" }
                                    StyledButton { text: "Ficheiros (FTP)"; chip: true; iconName: "folder" }
                                    StyledButton { text: "Esquecer esta consola"; chip: true; danger: true }
                                }
                                StyledButton {
                                    text: "Enviar a partir deste PC para a consola"
                                    chip: true
                                    maximumWidth: fitColumn.width
                                }
                            }
                        }
                        Plate {
                            level: "overlay"
                            Layout.fillWidth: true
                            Layout.preferredHeight: menuColumn.implicitHeight + 2 * Theme.space1
                            Layout.alignment: Qt.AlignTop
                            radius: Theme.radiusRow + Theme.space1
                            Column {
                                id: menuColumn
                                anchors.fill: parent
                                anchors.margins: Theme.space1
                                StyledMenuItem { width: parent.width; text: "Download to this PC"; iconName: "download" }
                                StyledMenuItem { width: parent.width; text: "Rename…"; iconName: "pencil"; highlighted: true }
                                StyledMenuItem { width: parent.width; text: "Delete from the console…"; iconName: "trash"; danger: true }
                            }
                        }
                    }
                }
            }
        }
    }
}
