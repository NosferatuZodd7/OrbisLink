// SPDX-License-Identifier: AGPL-3.0-or-later
//
// A short banner under the console cards about OrbisLink TV, the same
// author's app for Android TV: its logo and its name on the cards' glass.
// A click opens the details (a screenshot, what it does, how to install it,
// the releases page as a button and as a QR code). The "×", or "Don't show
// again" in the details, turns it off for good; Settings › General turns it
// back on. It is static: no network requests, nothing counted.
//
// The page shows it only with at least one console saved and never while
// Remote Play streams (StreamArea).
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic
import QtQuick.Layouts

Item {
    id: tip
    objectName: "siblingTip"

    readonly property string releasesUrl: "https://github.com/NosferatuZodd7/OrbisLinkTV/releases"

    implicitHeight: 72
    height: 72

    function dismiss() {
        app.setShowSiblingTip(false)
    }
    function openDetails() {
        details.open()
    }

    AbstractButton {
        id: face
        objectName: "siblingTipCard"
        anchors.fill: parent
        hoverEnabled: true
        onClicked: tip.openDetails()

        Accessible.role: Accessible.Button
        Accessible.name: "OrbisLink TV"
        Accessible.description: qsTr("Tip: OrbisLink TV, Remote Play for Android TV, by the same author.")

        HoverHandler { cursorShape: Qt.PointingHandCursor }

        // The same glass and corner as a console card that is not in use.
        background: Plate {
            hoverable: true
            color: face.hovered ? (Theme.light ? Qt.rgba(1, 1, 1, 0.66) : Qt.rgba(1, 1, 1, 0.085))
                                : (Theme.light ? Qt.rgba(1, 1, 1, 0.48) : Qt.rgba(1, 1, 1, 0.055))
            Rectangle {
                visible: face.visualFocus
                anchors.fill: parent
                radius: parent.radius
                color: "transparent"
                border.width: 2
                border.color: Theme.accent
            }
        }

        contentItem: RowLayout {
            spacing: 14
            Image {
                Layout.leftMargin: 12
                Layout.preferredWidth: 48
                Layout.preferredHeight: 48
                source: "qrc:/icons/sibling/tv-logo.png"
                smooth: true
                mipmap: true
            }
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 1
                Text {
                    textFormat: Text.PlainText
                    Layout.fillWidth: true
                    text: "OrbisLink TV"
                    color: Theme.ink
                    font.family: Theme.fontDisplay
                    font.pixelSize: Theme.fontCardTitle
                    font.weight: Font.Bold
                    elide: Text.ElideRight
                }
                Text {
                    textFormat: Text.PlainText
                    Layout.fillWidth: true
                    visible: tip.width >= 480
                    text: qsTr("Remote Play on your TV")
                    color: Theme.textSecondary
                    font.pixelSize: 13
                    elide: Text.ElideRight
                }
            }
            Tag {
                visible: tip.width >= 720
                text: "Android TV"
                iconName: "monitor"
            }
            Icon {
                name: "chevron-right"
                size: 16
                color: Theme.textSecondary
            }
            StyledToolButton {
                id: closeButton
                objectName: "siblingTipClose"
                Layout.rightMargin: 12
                implicitWidth: 32
                implicitHeight: 32
                iconName: "close"
                iconSize: 16
                onClicked: tip.dismiss()
                Accessible.name: qsTr("Remove this tip")
                ToolTip.visible: hovered
                ToolTip.text: qsTr("Remove this tip")
            }
        }
    }

    Dialog {
        id: details
        objectName: "siblingTipDetails"
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(680, parent.width - 48)
        modal: true
        padding: 0

        Overlay.modal: Rectangle { color: Theme.scrim }

        background: Plate {
            level: "secondary"
            radius: Theme.radiusDialog
            color: Theme.dialogFill
            border.color: Theme.light ? Qt.rgba(1, 1, 1, 1) : Theme.glassEdge
        }

        enter: Transition {
            NumberAnimation { property: "opacity"; from: 0; to: 1; duration: Theme.normal; easing.type: Theme.easeOut }
            NumberAnimation { property: "scale"; from: 0.98; to: 1; duration: Theme.normal; easing.type: Theme.easeOut }
        }
        exit: Transition {
            NumberAnimation { property: "opacity"; from: 1; to: 0; duration: Theme.fast; easing.type: Theme.easeOut }
        }

        header: DialogHeader {
            eyebrow: qsTr("From the same author")
            title: "OrbisLink TV"
            dialog: details
        }

        contentItem: Item {
            implicitHeight: body.implicitHeight + Theme.dialogInner
            ColumnLayout {
                id: body
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: parent.top
                anchors.leftMargin: Theme.dialogMargin
                anchors.rightMargin: Theme.dialogMargin
                spacing: 18

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 22

                    ColumnLayout {
                        Layout.fillWidth: true
                        Layout.alignment: Qt.AlignTop
                        spacing: 12
                        RowLayout {
                            spacing: 14
                            Image {
                                Layout.preferredWidth: 56
                                Layout.preferredHeight: 56
                                // From the native 256 render, like the app's own orb: no
                                // file is drawn at 56, and the 96 one would be stretched at 2x.
                                source: "qrc:/icons/sibling/tv-logo-256.png"
                                sourceSize.width: 112
                                sourceSize.height: 112
                                smooth: true
                                mipmap: true
                            }
                            Tag {
                                text: "Android TV"
                                iconName: "monitor"
                            }
                        }
                        Text {
                            textFormat: Text.PlainText
                            Layout.fillWidth: true
                            text: qsTr("OrbisLink TV brings Remote Play to Android TV: play your PS4 or PS5 on the "
                                       + "TV with the remote or a gamepad. It is free and open source.")
                            color: Theme.text
                            font.pixelSize: Theme.fontBody
                            lineHeight: 1.3
                            wrapMode: Text.WordWrap
                        }
                        Text {
                            textFormat: Text.PlainText
                            Layout.fillWidth: true
                            text: qsTr("To install it, download the APK from the releases page and install it "
                                       + "on the TV.")
                            color: Theme.textSecondary
                            font.pixelSize: Theme.fontSmall + 1
                            lineHeight: 1.25
                            wrapMode: Text.WordWrap
                        }
                        StyledButton {
                            objectName: "siblingTipLink"
                            primary: true
                            iconName: "external-link"
                            text: qsTr("Open releases page")
                            onClicked: Qt.openUrlExternally(tip.releasesUrl)
                        }
                    }

                    // The same address as a QR code, for a phone: drawn 3 px
                    // a module, without smoothing, on its own white tile.
                    ColumnLayout {
                        Layout.alignment: Qt.AlignTop
                        spacing: 8
                        Rectangle {
                            Layout.alignment: Qt.AlignHCenter
                            implicitWidth: 135
                            implicitHeight: 135
                            radius: 10
                            color: "#FFFFFF"
                            Image {
                                anchors.centerIn: parent
                                width: 123
                                height: 123
                                source: "qrc:/icons/sibling/releases-qr.png"
                                smooth: false
                                mipmap: false
                                Accessible.role: Accessible.Graphic
                                Accessible.name: tip.releasesUrl
                            }
                        }
                        Text {
                            textFormat: Text.PlainText
                            Layout.preferredWidth: 135
                            horizontalAlignment: Text.AlignHCenter
                            text: qsTr("Scan to open the releases page")
                            color: Theme.textSecondary
                            font.pixelSize: Theme.fontSmall
                            wrapMode: Text.WordWrap
                        }
                    }
                }

                // One of its own screens, smaller when the window is short.
                Image {
                    readonly property real fitHeight: Math.min(body.width * 9 / 16,
                                                               details.parent ? details.parent.height - 560 : 0)
                    visible: fitHeight >= 120
                    Layout.fillWidth: true
                    Layout.preferredHeight: visible ? fitHeight : 0
                    source: "qrc:/icons/sibling/tv-consoles.png"
                    fillMode: Image.PreserveAspectFit
                    smooth: true
                    mipmap: true
                    Accessible.role: Accessible.Graphic
                    Accessible.name: qsTr("OrbisLink TV's console screen")
                }
            }
        }

        footer: Item {
            implicitHeight: Theme.dialogFooter
            Rectangle {
                anchors.top: parent.top
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.leftMargin: Theme.dialogMargin
                anchors.rightMargin: Theme.dialogMargin
                height: 1
                color: Theme.glassEdge
            }
            RowLayout {
                anchors.fill: parent
                anchors.margins: Theme.dialogInner
                anchors.leftMargin: Theme.dialogMargin
                anchors.rightMargin: Theme.dialogMargin
                spacing: 8
                StyledButton {
                    objectName: "siblingTipDontShow"
                    text: qsTr("Don't show again")
                    onClicked: {
                        details.close()
                        tip.dismiss()
                    }
                }
                Item { Layout.fillWidth: true }
                StyledButton {
                    text: qsTr("Close")
                    minimumWidth: 90
                    onClicked: details.close()
                }
            }
        }
    }
}
