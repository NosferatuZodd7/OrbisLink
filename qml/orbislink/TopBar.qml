// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The toolbar: a chrome band across the top of the page. On the left, the
// console in use (a click switches to another); next to it its three
// services, each named with its state; on the right the actions always at
// hand: check the services again, the log, the transfers (lit while open,
// with the queue's count).
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

Plate {
    id: bar
    level: "chrome"
    radius: Theme.corner(height)

    property int transfers: 0
    property bool transfersOpen: false
    property bool transfersAllowed: true
    signal transfersToggled()
    signal logRequested()

    // The room left for the chip and the services, once the tools have theirs.
    readonly property real room: width - 2 * Theme.space2 - tools.width - 2 * Theme.space3
    readonly property real servicesFull: rp.fullWidth + ftp.fullWidth + installer.fullWidth + 2 * Theme.space1
                                         + (novaService.visible ? novaService.fullWidth + services.spacing : 0)
                                         + 2 * Theme.space1 + Theme.space3
    // The services fold to their icons first, so a full chip (a short name,
    // its tag and its state, about 360 px) keeps its room; the chip folds to
    // its kind, name and icon only when even that leaves it under 300 px.
    readonly property bool servicesCompact: room - servicesFull < Theme.chipRoom
    readonly property bool chipCompact: room - (servicesCompact ? group.width + Theme.space3 : servicesFull) < Theme.chipFoldWidth

    RowLayout {
        anchors.fill: parent
        anchors.leftMargin: Theme.space2
        anchors.rightMargin: Theme.space2
        spacing: Theme.space3

        ConsoleChip {
            Layout.maximumWidth: Math.max(0, bar.room - (group.visible ? group.width + Theme.space3 : 0))
            compact: bar.chipCompact
            onShowConsoles: window.showConsoles()
        }

        // The services, each a name and a shape for its state.
        Rectangle {
            id: group
            visible: app.consoles.length > 0
            implicitWidth: services.implicitWidth + 2 * Theme.space1
            implicitHeight: Theme.toolbarGroupHeight
            radius: Theme.corner(height)
            color: "transparent"
            border.width: Theme.hairline
            border.color: Theme.strokeSubtle
            Row {
                id: services
                anchors.centerIn: parent
                spacing: Theme.space1
                ServiceIndicator {
                    id: rp
                    label: qsTr("Remote Play")
                    compact: bar.servicesCompact
                    iconName: "gamepad"
                    state_: app.remotePlayState
                    hint: app.remotePlayHint
                }
                ServiceIndicator {
                    id: ftp
                    label: qsTr("FTP")
                    compact: bar.servicesCompact
                    iconName: "folder"
                    state_: app.ftpState
                    hint: app.ftpHint
                }
                ServiceIndicator {
                    id: installer
                    label: qsTr("Installer")
                    compact: bar.servicesCompact
                    iconName: "package"
                    state_: app.installerState
                    hint: app.installerHint
                }
                // Only in builds with NOVA: a click opens its page.
                ServiceIndicator {
                    id: novaService
                    objectName: "novaService"
                    visible: novaState.built
                    label: qsTr("NOVA")
                    compact: bar.servicesCompact
                    iconName: "sparkle"
                    state_: novaState.mark
                    stateWord: novaState.word
                    hint: qsTr("Open NOVA's page")
                    opens: true
                    onClicked: window.goTo("nova")
                }
            }
        }

        Item { Layout.fillWidth: true }

        Row {
            id: tools
            spacing: Theme.space3
            StyledToolButton {
                iconName: "refresh"
                ToolTip.visible: hovered
                ToolTip.delay: Theme.tooltipDelay
                ToolTip.text: qsTr("Check the services now")
                onClicked: app.checkServicesNow()
            }
            StyledToolButton {
                iconName: "log"
                ToolTip.visible: hovered
                ToolTip.delay: Theme.tooltipDelay
                ToolTip.text: qsTr("Log and diagnostics (Ctrl+L)")
                onClicked: bar.logRequested()
            }
            // The transfers: the icon and, with jobs, their count beside it.
            StyledToolButton {
                id: transfersButton
                iconName: "arrow-up-down"
                active: bar.transfersOpen
                implicitWidth: bar.transfers > 0 ? transfersRow.implicitWidth + 2 * Theme.space2 : Theme.controlHeight
                implicitHeight: Theme.controlHeight
                Accessible.name: qsTr("Transfers") + (bar.transfers > 0 ? " (" + bar.transfers + ")" : "")
                ToolTip.visible: hovered
                ToolTip.delay: Theme.tooltipDelay
                ToolTip.text: bar.transfersAllowed ? qsTr("The queue and the console's files (F9)") : window.panelLockReason
                onClicked: bar.transfersToggled()
                contentItem: Item {
                    Row {
                        id: transfersRow
                        x: Math.round((parent.width - width) / 2)
                        anchors.verticalCenter: parent.verticalCenter
                        spacing: Theme.space2
                        Icon {
                            anchors.verticalCenter: parent.verticalCenter
                            name: transfersButton.iconName
                            size: transfersButton.iconSize
                            color: bar.transfersAllowed ? transfersButton.tone : Theme.textTertiary
                        }
                        Tag {
                            visible: bar.transfers > 0
                            anchors.verticalCenter: parent.verticalCenter
                            text: bar.transfers
                        }
                    }
                }
            }
        }
    }
}
