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

    // The card padding around the logo (iconHero).
    implicitHeight: Theme.iconHero + 2 * Theme.cardPadding
    height: implicitHeight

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

        // A card like the consoles' (raised, with the hover wash).
        background: Plate {
            id: facePlate
            hoverable: true
            FocusRing {
                radius: Theme.around(facePlate.radius, gap)
                visible: face.visualFocus
            }
        }

        leftPadding: Theme.cardPadding
        rightPadding: Theme.space3
        contentItem: RowLayout {
            spacing: Theme.space3
            Image {
                Layout.preferredWidth: Theme.iconHero
                Layout.preferredHeight: Theme.iconHero
                source: "qrc:/icons/sibling/tv-logo.png"
                smooth: true
                mipmap: true
            }
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 0
                ElideText {
                    Layout.fillWidth: true
                    text: "OrbisLink TV"
                    font: Theme.typeCardTitle
                }
                ElideText {
                    Layout.fillWidth: true
                    visible: tip.width >= 480
                    text: qsTr("Remote Play on your TV")
                    color: Theme.textSecondary
                    font: Theme.typeBody
                }
            }
            Tag {
                visible: tip.width >= 720
                text: "Android TV"
                iconName: "monitor"
            }
            Icon {
                name: "chevron-right"
                size: Theme.iconControl
                color: Theme.textSecondary
            }
            StyledToolButton {
                id: closeButton
                objectName: "siblingTipClose"
                chip: true
                iconName: "close"
                onClicked: tip.dismiss()
                Accessible.name: qsTr("Remove this tip")
                ToolTip.visible: hovered
                ToolTip.delay: Theme.tooltipDelay
                ToolTip.text: qsTr("Remove this tip")
            }
        }
    }

    GlassDialog {
        id: details
        objectName: "siblingTipDetails"
        size: "large"
        title: "OrbisLink TV"
        eyebrow: qsTr("From the same author")

        contentItem: GlassDialog.Body {
            id: body
            spacing: Theme.space4

            RowLayout {
                Layout.fillWidth: true
                spacing: Theme.space6

                ColumnLayout {
                    Layout.fillWidth: true
                    Layout.alignment: Qt.AlignTop
                    spacing: Theme.space3
                    RowLayout {
                        spacing: Theme.space3
                        Image {
                            Layout.preferredWidth: Theme.controlHeightLarge + Theme.space3
                            Layout.preferredHeight: Theme.controlHeightLarge + Theme.space3
                            // From the native 256 render, like the app's own orb: no
                            // file is drawn at 56, and the 96 one would be stretched at 2x.
                            source: "qrc:/icons/sibling/tv-logo-256.png"
                            sourceSize.width: 2 * (Theme.controlHeightLarge + Theme.space3)
                            sourceSize.height: 2 * (Theme.controlHeightLarge + Theme.space3)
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
                        color: Theme.textPrimary
                        font: Theme.typeBody
                        lineHeightMode: Text.FixedHeight
                        lineHeight: Theme.lineBody
                        wrapMode: Text.WordWrap
                    }
                    Text {
                        textFormat: Text.PlainText
                        Layout.fillWidth: true
                        text: qsTr("To install it, download the APK from the releases page and install it "
                                   + "on the TV.")
                        color: Theme.textSecondary
                        font: Theme.typeBody
                        lineHeightMode: Text.FixedHeight
                        lineHeight: Theme.lineBody
                        wrapMode: Text.WordWrap
                    }
                    StyledButton {
                        objectName: "siblingTipLink"
                        primary: true
                        iconName: "external-link"
                        text: qsTr("Open releases page")
                        maximumWidth: body.width
                        onClicked: Qt.openUrlExternally(tip.releasesUrl)
                    }
                }

                // The same address as a QR code, for a phone: drawn 3 px
                // a module, without smoothing, on its own white tile.
                ColumnLayout {
                    Layout.alignment: Qt.AlignTop
                    spacing: Theme.space2
                    Rectangle {
                        Layout.alignment: Qt.AlignHCenter
                        implicitWidth: qr.width + 2 * Theme.space3
                        implicitHeight: implicitWidth
                        radius: Theme.radiusRow
                        color: Theme.qrTile
                        Image {
                            id: qr
                            anchors.centerIn: parent
                            width: Theme.qrSize
                            height: Theme.qrSize
                            source: "qrc:/icons/sibling/releases-qr.png"
                            smooth: false
                            mipmap: false
                            Accessible.role: Accessible.Graphic
                            Accessible.name: tip.releasesUrl
                        }
                    }
                    Text {
                        textFormat: Text.PlainText
                        Layout.preferredWidth: qr.width + 2 * Theme.space3
                        horizontalAlignment: Text.AlignHCenter
                        text: qsTr("Scan to open the releases page")
                        color: Theme.textSecondary
                        font: Theme.typeCaption
                        wrapMode: Text.WordWrap
                    }
                }
            }

            // One of its own screens, smaller when the window is short.
            Image {
                readonly property real fitHeight: Math.min(body.width * 9 / 16,
                                                           details.parent ? details.parent.height - Theme.tipShotReserve : 0)
                visible: fitHeight >= Theme.tipShotMin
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

        footer: GlassDialog.Footer {
            leading: StyledButton {
                objectName: "siblingTipDontShow"
                subtle: true
                text: qsTr("Don't show again")
                onClicked: {
                    details.close()
                    tip.dismiss()
                }
            }
            StyledButton {
                text: qsTr("Close")
                onClicked: details.close()
            }
        }
    }
}
