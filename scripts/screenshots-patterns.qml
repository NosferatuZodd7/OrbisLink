// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Only for scripts/screenshots.sh, never built into the app: the shared
// patterns, one of each, drawn from the theme's tokens over the window (the
// driver's scenes "patterns" and "states", shots 99-patterns.png and
// 99-states.png): the page header, list rows, progress, a dialog (its
// header, body and footer, drawn in place), banners, a toast; then the state
// views. Narrow boxes show a banner, a dialog footer, a page header and a
// state view that stack or wrap instead of overflowing. Example text only.
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

Rectangle {
    id: sheet
    anchors.fill: parent
    z: 1000
    color: Theme.backdropBase
    // "patterns" or "states": which of the two pictures.
    property string part: "patterns"

    GlassBackground { anchors.fill: parent }

    Plate {
        level: "content"
        anchors.fill: parent
        anchors.margins: Theme.paneGap

        Flickable {
            id: flick
            anchors.fill: parent
            anchors.margins: Theme.space2
            leftMargin: Theme.pagePadding - Theme.space2
            rightMargin: Theme.pagePadding - Theme.space2
            topMargin: Theme.pagePadding - Theme.space2
            bottomMargin: Theme.pagePadding - Theme.space2
            contentHeight: page.implicitHeight
            clip: true

            ColumnLayout {
                id: page
                width: flick.width - flick.leftMargin - flick.rightMargin
                spacing: Theme.space4

                PageHeader {
                    visible: sheet.part === "patterns"
                    title: "Payloads"
                    subtitle: "PS5 · etaHEN and the autoloader · 3 payloads, 2 auto-start, 2 folders"
                    StyledButton { text: "Quarto PS5"; iconName: "monitor"; opensMenu: true }
                    StyledToolButton { iconName: "refresh"; ToolTip.text: "Refresh" }
                    StyledButton { text: "Send from this PC…"; iconName: "upload"; primary: true }
                }

                RowLayout {
                    visible: sheet.part === "patterns"
                    Layout.fillWidth: true
                    spacing: Theme.space8

                    // ── Left: rows, progress, toast
                    ColumnLayout {
                        Layout.alignment: Qt.AlignTop
                        Layout.preferredWidth: 1
                        Layout.fillWidth: true
                        spacing: Theme.space3

                        Eyebrow { text: "List rows: 56 two-line, 40 one-line; rest, selected" }
                        Plate {
                            Layout.fillWidth: true
                            Layout.preferredHeight: rows.implicitHeight + 2 * Theme.space2
                            Column {
                                id: rows
                                anchors.fill: parent
                                anchors.margins: Theme.space2
                                Repeater {
                                    model: [
                                        { meta: "Autor de Exemplo · v1.8.0", sel: false, act: "Install", icon: "download" },
                                        { meta: "Autor de Exemplo · v1.8.0", sel: true, act: "Update", icon: "arrow-up" },
                                        { meta: "", sel: false, act: "Run", icon: "play" }
                                    ]
                                    ListRow {
                                        id: row
                                        required property var modelData
                                        required property int index
                                        width: rows.width
                                        title: "Emulador de Exemplo"
                                        meta: modelData.meta
                                        metaMono: true
                                        trailing: "22 MB"
                                        selected: modelData.sel
                                        hasMenu: true
                                        leading: Rectangle {
                                            width: row.meta.length > 0 ? Theme.space10 : Theme.space6
                                            height: width
                                            radius: Theme.radiusRow
                                            color: Theme.accentSubtle
                                        }
                                        StyledButton { chip: true; text: row.modelData.act; iconName: row.modelData.icon }
                                    }
                                }
                            }
                        }

                        Eyebrow { text: "Progress and busy: 6 px track, no knob; spinner; pulse (3 beats)" }
                        ProgressTrack { Layout.fillWidth: true; value: 0.42; valueText: "42 % · about 12 s left" }
                        RowLayout {
                            spacing: Theme.space2
                            Spinner { running: true }
                            Text { text: "Connecting…"; font: Theme.typeBody; color: Theme.textSecondary }
                            Item { implicitWidth: Theme.space4 }
                            Pulse {}
                            Text { text: "Waiting"; font: Theme.typeBody; color: Theme.textSecondary }
                        }

                        Eyebrow { text: "Toast" }
                        Toast {
                            Layout.alignment: Qt.AlignLeft
                            tone: "ok"
                            text: "exemplo-ftp.elf was sent to Quarto PS5"
                            actionText: "Show"
                            timeout: 0
                            Component.onCompleted: show()
                        }
                    }

                    // ── Middle: banners, dialog
                    ColumnLayout {
                        Layout.alignment: Qt.AlignTop
                        Layout.preferredWidth: 1
                        Layout.fillWidth: true
                        spacing: Theme.space3

                        Eyebrow { text: "Banners" }
                        Banner {
                            Layout.fillWidth: true
                            tone: "warn"
                            text: "These apps are for a jailbroken console."
                            StyledButton { chip: true; text: "Open Settings › Consoles" }
                        }
                        Banner {
                            Layout.fillWidth: true
                            tone: "error"
                            closable: true
                            text: "Quarto PS5's FTP is not answering. Check that etaHEN is running."
                            StyledButton { chip: true; iconName: "refresh"; text: "Read the console again" }
                        }

                        Eyebrow { text: "Dialog: header, body, footer (Cancel holds the focus)" }
                        Plate {
                            id: dialogSheet
                            level: "dialog"
                            Layout.fillWidth: true
                            Layout.maximumWidth: Theme.dialogSmall
                            Layout.preferredHeight: dialogColumn.implicitHeight
                            Column {
                                id: dialogColumn
                                width: parent.width
                                DialogHeader {
                                    width: parent.width
                                    title: "Delete exemplo-ftp.elf from the console?"
                                    closable: true
                                }
                                Text {
                                    x: Theme.dialogPadding
                                    width: parent.width - 2 * Theme.dialogPadding
                                    wrapMode: Text.WordWrap
                                    text: "It is removed from /data/etaHEN/payloads on Quarto PS5. A copy on this PC stays."
                                    font: Theme.typeBody
                                    color: Theme.textSecondary
                                }
                                Item { width: 1; height: Theme.dialogPadding }
                                GlassDialog.Footer {
                                    width: parent.width
                                    StyledButton { text: "Cancel"; Component.onCompleted: forceActiveFocus(Qt.TabFocusReason) }
                                    StyledButton { text: "Delete"; iconName: "trash"; danger: true; solid: true }
                                }
                            }
                        }

                    }

                    // ── Right: fit
                    ColumnLayout {
                        Layout.alignment: Qt.AlignTop
                        Layout.preferredWidth: 1
                        Layout.fillWidth: true
                        spacing: Theme.space3

                        Eyebrow { text: "Fit: narrow, they stack (pt-PT)" }
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: Theme.space3
                            Banner {
                                Layout.preferredWidth: Theme.space12 * 5
                                tone: "info"
                                text: "O modo avançado está ligado."
                                StyledButton { chip: true; text: "Abrir as Definições" }
                            }
                            Plate {
                                level: "raised"
                                Layout.preferredWidth: Theme.space12 * 5
                                Layout.preferredHeight: narrowFoot.implicitHeight
                                GlassDialog.Footer {
                                    id: narrowFoot
                                    width: parent.width
                                    divider: false
                                    leading: StyledButton { text: "Ignorar"; subtle: true }
                                    StyledButton { text: "Manter ambos"; iconName: "copy" }
                                    StyledButton { text: "Substituir"; primary: true }
                                }
                            }
                        }
                    }
                }

                Eyebrow { visible: sheet.part === "states"; text: "State views: empty, error with Details open, loading (after 300 ms)" }
                RowLayout {
                    visible: sheet.part === "states"
                    Layout.fillWidth: true
                    spacing: Theme.cardGap
                    Repeater {
                        model: ["empty", "error", "loading"]
                        Plate {
                            id: stateCard
                            required property string modelData
                            Layout.fillWidth: true
                            Layout.fillHeight: true
                            Layout.preferredWidth: 1
                            // The row takes the tallest card's height; the others stretch to it.
                            Layout.preferredHeight: Math.max(Theme.space12 * 5, stateView.implicitHeight + 2 * Theme.space6)
                            StateView {
                                id: stateView
                                anchors.centerIn: parent
                                width: parent.width - 2 * Theme.space6
                                kind: stateCard.modelData
                                title: stateCard.modelData === "empty" ? "Add your first console"
                                     : stateCard.modelData === "error" ? "The catalog could not be read"
                                     : "Reading…"
                                text: stateCard.modelData === "empty"
                                      ? "A PS4 or a PS5 on this network. It is found by itself, or typed in."
                                      : "Check this PC's internet connection, then try again."
                                details: stateCard.modelData === "error"
                                         ? "Couldn't connect to server (catalog.example, 443)" : ""
                                detailsOpen: true
                                StyledButton {
                                    primary: true
                                    iconName: stateCard.modelData === "error" ? "refresh" : "plus"
                                    text: stateCard.modelData === "error" ? "Try again" : "Add console"
                                }
                                StyledButton {
                                    subtle: true
                                    text: stateCard.modelData === "error" ? "Stores" : "Setup wizard"
                                }
                            }
                        }
                    }
                }
                Eyebrow { visible: sheet.part === "states"; text: "Fit, pt-PT: a narrow state view wraps its buttons; a narrow page header puts its actions under the summary" }
                RowLayout {
                    visible: sheet.part === "states"
                    Layout.fillWidth: true
                    spacing: Theme.cardGap
                    Plate {
                        Layout.preferredWidth: Theme.space12 * 7
                        Layout.fillHeight: true
                        Layout.preferredHeight: narrowState.implicitHeight + 2 * Theme.space6
                        StateView {
                            id: narrowState
                            anchors.centerIn: parent
                            width: parent.width - 2 * Theme.space6
                            kind: "offline"
                            title: "O FTP não responde"
                            text: "As capturas são lidas por FTP:\n• liga o etaHEN;\n• liga o servidor de FTP."
                            StyledButton { primary: true; iconName: "refresh"; text: "Tentar de novo" }
                            StyledButton { iconName: "folder"; text: "Abrir o separador Ficheiros (FTP)" }
                        }
                    }
                    Plate {
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        Layout.preferredHeight: narrowHeader.implicitHeight + 2 * padding
                        PageHeader {
                            id: narrowHeader
                            anchors.left: parent.left
                            anchors.top: parent.top
                            anchors.margins: parent.padding
                            width: Theme.space12 * 8
                            rule: false
                            title: "Cofre de jogos guardados"
                            subtitle: "Cópias de segurança dos teus jogos guardados, neste PC"
                            StyledButton { text: "Sala PS4"; iconName: "monitor"; opensMenu: true }
                            StyledToolButton { iconName: "refresh"; ToolTip.text: "Atualizar" }
                            StyledButton { text: "Fazer cópia de segurança"; iconName: "save"; primary: true }
                        }
                    }
                }
            }
        }
    }
}
