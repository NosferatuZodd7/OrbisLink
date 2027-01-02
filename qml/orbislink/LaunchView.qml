// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Remote Play's launch view, from "Change ›" on the card in use: a way back
// ("Your consoles › Remote Play"), then the stage, dark in every theme, with
// the Orbit scene still behind (painted once, clipped to the stage's
// corners): the console as type (kind, name, address, jailbreak, state), the
// account it plays as, the quality the next connection asks for (the same
// saved setting as Settings → Remote Play, and the session's own), what
// else applies, and Play. Connecting, Play turns into what is under way, the
// quality waits, and Cancel stops it.
//
// Everything acts through the card in use (`card`): its state, its main
// action (Play, Wake, Register this PC, Cancel), its account menu and Files,
// so the launch view and the card never disagree.
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import "Orbit.mjs" as Orbit

FocusScope {
    id: view

    property Item card: null
    property bool built: false
    signal back()
    signal moreSettings()

    readonly property var look: Theme.stageLook
    readonly property bool busy: card !== null && card.busy
    readonly property bool ps5: built && stream.consolePs5
    readonly property int resolution: built ? stream.requestedResolution : 720
    readonly property int fps: built ? stream.requestedFps : 60
    readonly property var resolutions: [1080, 720, 540, 360]

    // The same as the bar's menu during a session: saved for the next
    // connection, and the session's own (a connection under way takes it once in).
    function setQuality(res, rate) {
        app.setStreamQuality(res, rate)
        if (built)
            stream.changeQuality(res, rate)
    }

    Keys.onEscapePressed: view.back()
    onVisibleChanged: if (visible) Qt.callLater(function () { (mainButton.enabled ? mainButton : backButton).forceActiveFocus(Qt.TabFocusReason) })

    // The way back.
    Row {
        id: crumbs
        spacing: Theme.space2
        StyledButton {
            id: backButton
            anchors.verticalCenter: parent.verticalCenter
            chip: true
            subtle: true
            iconName: "arrow-left"
            ToolTip.visible: hovered
            ToolTip.delay: Theme.tooltipDelay
            ToolTip.text: qsTr("Back to your consoles (Esc)")
            onClicked: view.back()
        }
        Text {
            textFormat: Text.PlainText
            anchors.verticalCenter: parent.verticalCenter
            text: qsTr("Your consoles")
            color: crumbHover.hovered ? Theme.textPrimary : Theme.textSecondary
            font: Theme.typeBody
            HoverHandler { id: crumbHover; cursorShape: Qt.PointingHandCursor }
            TapHandler { onTapped: view.back() }
        }
        Icon {
            anchors.verticalCenter: parent.verticalCenter
            name: "chevron-right"
            size: Theme.iconInline
            color: Theme.textTertiary
        }
        Text {
            textFormat: Text.PlainText
            anchors.verticalCenter: parent.verticalCenter
            text: qsTr("Remote Play")
            color: Theme.textPrimary
            font: Theme.typeBodyStrong
        }
    }

    Flickable {
        id: scroll
        anchors.fill: parent
        anchors.topMargin: crumbs.height + Theme.space4
        contentWidth: width
        contentHeight: stage.height
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: ThemedScrollBar { policy: ScrollBar.AsNeeded }

        Item {
            id: stage
            width: scroll.width
            height: Math.ceil(content.implicitHeight) + 2 * Theme.space8

            Rectangle {
                anchors.fill: parent
                radius: Theme.radiusCard
                color: Theme.stageIdle
            }
            // The Orbit scene, still, painted once (and again only when the
            // stage's size has settled), clipped to the stage's corners.
            Canvas {
                id: still
                anchors.fill: parent
                onPaint: {
                    var ctx = getContext("2d")
                    ctx.reset()
                    var r = Theme.radiusCard, w = width, h = height
                    ctx.beginPath()
                    ctx.moveTo(r, 0)
                    ctx.arcTo(w, 0, w, h, r)
                    ctx.arcTo(w, h, 0, h, r)
                    ctx.arcTo(0, h, 0, 0, r)
                    ctx.arcTo(0, 0, w, 0, r)
                    ctx.closePath()
                    ctx.clip()
                    Orbit.render(ctx, Orbit.STILL.t, w, h, Theme.stagePalette, Orbit.STILL.loop)
                }
                Timer {
                    id: repaint
                    interval: Theme.repaintSettle
                    onTriggered: still.requestPaint()
                }
                onWidthChanged: repaint.restart()
                onHeightChanged: repaint.restart()
                Connections {
                    target: Theme
                    function onStagePaletteChanged() { still.requestPaint() }
                }
            }
            // The words stand on the dark side; the scene shows on the right.
            Rectangle {
                anchors.fill: parent
                radius: Theme.radiusCard
                gradient: Gradient {
                    orientation: Gradient.Horizontal
                    GradientStop { position: 0.0; color: Theme.stageScrimStart }
                    GradientStop { position: 0.52; color: Theme.stageScrimMid }
                    GradientStop { position: 1.0; color: Theme.stageScrimEnd }
                }
                border.width: Theme.hairline
                border.color: Theme.hudEdge
            }

            ColumnLayout {
                id: content
                x: Theme.space8
                y: Theme.space8
                width: Math.min(stage.width - 2 * Theme.space8, Theme.stateViewWidth + Theme.space12 * 2)
                spacing: 0

                // The console as type: the kind, and its state.
                Row {
                    spacing: Theme.space3
                    Text {
                        id: kind
                        textFormat: Text.PlainText
                        text: view.card && view.card.known ? view.card.kind.toUpperCase() : qsTr("Console")
                        color: Theme.onStage
                        font: Theme.typeHero
                    }
                    Row {
                        anchors.verticalCenter: kind.verticalCenter
                        spacing: Theme.space2
                        Icon {
                            anchors.verticalCenter: parent.verticalCenter
                            name: view.card ? Theme.stateIcon(view.card.mood) : ""
                            size: Theme.iconControl
                            spinning: view.busy
                            color: view.card ? Theme.stateTone(view.card.mood, view.look) : Theme.onStageMuted
                        }
                        Text {
                            textFormat: Text.PlainText
                            anchors.verticalCenter: parent.verticalCenter
                            text: view.card ? view.card.statusText : ""
                            color: view.card ? Theme.stateText(view.card.mood, view.look) : Theme.onStageMuted
                            font: Theme.typeBodyStrong
                        }
                    }
                }
                // The name, the address, the jailbreak.
                Row {
                    Layout.topMargin: Theme.space1
                    Layout.maximumWidth: content.width
                    spacing: Theme.space3
                    ElideText {
                        id: nameText
                        anchors.verticalCenter: parent.verticalCenter
                        width: Math.min(Math.ceil(implicitWidth), content.width - addressText.width - henTag.width - 2 * Theme.space3)
                        text: view.card ? view.card.shownName : ""
                        color: Theme.onStage
                        font: Theme.typeCardTitle
                    }
                    Text {
                        id: addressText
                        textFormat: Text.PlainText
                        width: Math.ceil(implicitWidth)
                        anchors.baseline: nameText.baseline
                        text: view.card ? view.card.address : ""
                        color: Theme.onStageMuted
                        font: Theme.typeMono
                    }
                    Tag {
                        id: henTag
                        y: Math.round((parent.height - height) / 2)
                        visible: view.card !== null && view.card.jailbreak.length > 0 && view.card.ftpAvailable
                        width: visible ? implicitWidth : 0
                        look: view.look
                        tone: "brass"
                        text: view.card ? view.card.jailbreak : ""
                    }
                }
                // The account it plays as (the card's menu).
                Row {
                    Layout.topMargin: Theme.space4
                    visible: view.card !== null && view.card.showsAccount
                    spacing: Theme.space2
                    Text {
                        textFormat: Text.PlainText
                        anchors.verticalCenter: parent.verticalCenter
                        width: Math.ceil(implicitWidth)
                        text: qsTr("Plays as")
                        color: Theme.onStageMuted
                        font: Theme.marks ? Theme.typeLabelAsIs : Theme.typeBody
                    }
                    StyledButton {
                        id: accountChip
                        look: view.look
                        chip: true
                        opensMenu: true
                        iconName: "user"
                        asIs: true
                        text: view.card ? view.card.accountLabel : ""
                        maximumWidth: content.width / 2
                        ToolTip.visible: hovered
                        ToolTip.delay: Theme.tooltipDelay
                        ToolTip.text: qsTr("The PSN account Remote Play uses on this console")
                        Accessible.description: ToolTip.text
                        onClicked: view.card.openAccountMenu(accountChip)
                    }
                }

                // The quality the next connection asks for.
                GridLayout {
                    Layout.topMargin: Theme.space6
                    columns: 2
                    columnSpacing: Theme.space4
                    rowSpacing: Theme.space2

                    Text {
                        textFormat: Text.PlainText
                        text: qsTr("Resolution")
                        color: Theme.onStageMuted
                        font: Theme.typeLabelAsIs
                    }
                    SegmentedControl {
                        id: resolutionChoice
                        asIs: true
                        look: view.look
                        enabled: !view.busy
                        Accessible.name: qsTr("Resolution")
                        // 1080p: a PS5 or a PS4 Pro (a PS4 sends 720p; the
                        // search does not tell a Pro apart).
                        model: view.resolutions.map(function (r) {
                            return r === 1080 && !view.ps5 ? qsTr("1080p (PS4 Pro)") : r + "p"
                        })
                        currentIndex: view.resolutions.indexOf(view.resolution)
                        onActivated: (i) => view.setQuality(view.resolutions[i], view.fps)
                    }
                    Text {
                        textFormat: Text.PlainText
                        text: qsTr("Frames")
                        color: Theme.onStageMuted
                        font: Theme.typeLabelAsIs
                    }
                    Row {
                        spacing: Theme.space3
                        SegmentedControl {
                            id: fpsChoice
                            look: view.look
                            enabled: !view.busy
                            Accessible.name: qsTr("Frames per second")
                            model: ["60", "30"]
                            currentIndex: view.fps === 30 ? 1 : 0
                            onActivated: (i) => view.setQuality(view.resolution, i === 1 ? 30 : 60)
                        }
                        Text {
                            textFormat: Text.PlainText
                            anchors.verticalCenter: fpsChoice.verticalCenter
                            text: qsTr("per second")
                            color: Theme.onStageMuted
                            font: Theme.typeCaption
                        }
                    }
                    Item { implicitWidth: 1 }
                    Flow {
                        Layout.preferredWidth: content.width - resolutionChoice.x
                        spacing: Theme.space2
                        Text {
                            textFormat: Text.PlainText
                            width: Math.ceil(implicitWidth)
                            height: Theme.chipHeight
                            verticalAlignment: Text.AlignVCenter
                            text: view.busy ? qsTr("Cancel to change the quality.") : qsTr("Applies from this connection.")
                            color: Theme.onStageMuted
                            font: Theme.typeCaption
                        }
                        StyledButton {
                            visible: !view.busy
                            look: view.look
                            chip: true
                            subtle: true
                            link: true
                            text: qsTr("More settings")
                            trailingIcon: "chevron-right"
                            ToolTip.visible: hovered
                            ToolTip.delay: Theme.tooltipDelay
                            ToolTip.text: qsTr("Bitrate, decoding, full screen, rumble, triggers and the touchpad")
                            Accessible.description: ToolTip.text
                            onClicked: view.moreSettings()
                        }
                    }
                }

                // What else applies.
                Text {
                    textFormat: Text.PlainText
                    Layout.topMargin: Theme.space6
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    text: qsTr("Controller: %1").arg(view.built && stream.gamepadName.length > 0
                                                      ? stream.gamepadName : qsTr("none connected"))
                          + "  ·  " + (view.built && stream.fullscreenOnConnect
                                       ? qsTr("Full screen on connect: on") : qsTr("Full screen on connect: off"))
                    color: Theme.onStageMuted
                    font: Theme.typeCaption
                }

                // Play (or what is under way, and Cancel), and Files, on one
                // 44 px line (the others centred on it), wrapping when narrow.
                Flow {
                    Layout.topMargin: Theme.space4
                    Layout.fillWidth: true
                    spacing: Theme.space3
                    StyledButton {
                        id: mainButton
                        look: view.look
                        large: true
                        primary: view.card !== null && view.card.available
                        maximumWidth: content.width
                        minimumWidth: Theme.space12 * 3
                        readonly property string step: !view.card ? ""
                            : view.card.stage === "waking" ? qsTr("Waking %1…").arg(view.card.shownName)
                            : qsTr("Connecting to %1…").arg(view.card.shownName)
                        text: !view.card ? ""
                            : view.busy ? step
                            : view.card.mood === "unregistered" ? qsTr("Register this PC")
                            : view.card.mood === "standby" ? qsTr("Wake")
                            : qsTr("Play")
                        iconName: view.busy ? "loader"
                                : view.card && view.card.mood === "unregistered" ? "link"
                                : view.card && view.card.mood === "standby" ? "power"
                                : "play"
                        // Under way, it only says so: Cancel stops it.
                        enabled: view.card !== null && view.card.available && (view.busy || !view.card.clickLocked)
                        focusPolicy: view.busy ? Qt.NoFocus : Qt.StrongFocus
                        onClicked: if (!view.busy) view.card.mainAction()
                    }
                    Item {
                        visible: view.busy
                        width: cancelButton.width
                        height: Theme.controlHeightLarge
                        StyledButton {
                            id: cancelButton
                            y: Math.round((parent.height - height) / 2)
                            look: view.look
                            text: qsTr("Cancel")
                            enabled: view.card !== null && view.card.cancelReady
                            onClicked: view.card.mainAction()
                        }
                        onVisibleChanged: if (visible) cancelButton.forceActiveFocus(Qt.TabFocusReason)
                    }
                    Item {
                        visible: !view.busy && view.card !== null && view.card.showsFiles
                        width: filesButton.width
                        height: Theme.controlHeightLarge
                        StyledButton {
                            id: filesButton
                            y: Math.round((parent.height - height) / 2)
                            look: view.look
                            iconName: "folder"
                            text: qsTr("Files (FTP)")
                            maximumWidth: content.width
                            enabled: view.card !== null && view.card.ftpAvailable && !view.card.clickLocked
                            ToolTip.visible: hovered
                            ToolTip.delay: Theme.tooltipDelay
                            ToolTip.text: view.card && view.card.filesReason.length > 0 ? view.card.filesReason
                                          : qsTr("Browse the console's files over FTP, without Remote Play")
                            onClicked: view.card.runAction("ftp")
                        }
                    }
                }
            }
        }
    }
}
