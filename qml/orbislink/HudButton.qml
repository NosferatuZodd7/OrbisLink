// SPDX-License-Identifier: AGPL-3.0-or-later
//
// A button of the bar over the picture: a 36 px pill on the stage's dark,
// whatever the theme. An icon, and words when there is room (a toggle says
// its state in them: "Mic: off", "Sound: on", "Recording 0:42"); `on` gives
// it a quiet fill (a state that is on, a menu's choice), `danger` the danger
// outline (rest mode, End the session), `lit` the danger fill (the
// microphone capturing), `dot` a red dot before the words (recording).
//
// The bar folds it: `words` false keeps the icon alone (the words go to the
// tooltip and the accessible name); fullWidth and iconWidth are its two
// widths, for the bar to work out what fits.
import QtQuick
import QtQuick.Controls.Basic

Rectangle {
    id: button

    property string iconName: ""
    property string text: ""
    property string trailingIcon: ""
    property string tip: ""
    property color tone: Theme.onStage
    property bool on: false
    // A unit is in its words ("720p"): never in a theme's capitals.
    property bool asIs: false
    property bool danger: false
    property bool lit: false
    property bool dot: false
    // Shown by the bar while it is wanted and not folded into "⋯" (from
    // the bar's level `foldAt` on); its words go from level `wordsOffAt` on.
    property bool wanted: true
    property int foldAt: 99
    property int wordsOffAt: 99
    readonly property int barLevel: parent && parent.barLevel !== undefined ? parent.barLevel : 0
    property bool words: barLevel < wordsOffAt
    visible: wanted && barLevel < foldAt

    signal clicked()
    signal rightClicked()

    readonly property var look: Theme.stageLook
    readonly property bool hovered: area.containsMouse
    readonly property bool showsWords: words && text.length > 0
    readonly property real iconPart: (iconName.length > 0 ? Theme.iconControl : 0)
                                     + (dot ? Theme.space2 : 0)
    readonly property real fullWidth: text.length === 0 ? height
        : Math.ceil(2 * Theme.space3 + iconPart + ((iconName.length > 0 || dot) ? Theme.space2 : 0)
                    + metrics.advanceWidth + (trailingIcon.length > 0 ? Theme.space1 + Theme.iconInline : 0))
    readonly property real iconWidth: iconName.length > 0 || dot ? height : fullWidth
    readonly property color ink: lit ? look.buttonDangerSolidText : danger ? look.buttonDangerText : tone

    implicitWidth: showsWords ? fullWidth : iconWidth
    implicitHeight: Theme.controlHeight
    radius: Theme.corner(height)
    color: lit ? look.buttonDangerSolidFill : on ? look.pressedFill : "transparent"
    border.width: danger && !lit ? Theme.hairline : 0
    border.color: look.buttonDangerEdge
    Behavior on color { ColorAnimation { duration: Theme.fast } }
    scale: area.pressed ? Theme.pressScale : 1.0
    Behavior on scale { NumberAnimation { duration: Theme.fast; easing.type: Easing.BezierSpline; easing.bezierCurve: Theme.ease } }

    TextMetrics {
        id: metrics
        font: button.asIs ? Theme.typeLabelAsIs : Theme.typeLabel
        text: button.text
    }

    // Hover and press, over its own fill.
    Rectangle {
        anchors.fill: parent
        radius: Theme.corner(height)
        color: area.pressed ? button.look.pressedFill : button.look.hoverFill
        visible: area.containsMouse
    }
    FocusRing {
        visible: button.activeFocus
        border.color: button.look.focusRing
    }

    Row {
        x: Math.round((parent.width - width) / 2)
        y: Math.round((parent.height - height) / 2)
        spacing: Theme.space2
        Rectangle {
            visible: button.dot
            anchors.verticalCenter: parent.verticalCenter
            width: Theme.space2
            height: Theme.space2
            radius: Theme.corner(width)
            color: button.lit ? button.ink : button.look.error
        }
        Icon {
            visible: button.iconName.length > 0
            anchors.verticalCenter: parent.verticalCenter
            name: button.iconName
            size: Theme.iconControl
            color: button.lit || button.danger ? button.ink : button.tone
        }
        Row {
            visible: button.showsWords
            anchors.verticalCenter: parent.verticalCenter
            spacing: Theme.space1
            Text {
                textFormat: Text.PlainText
                anchors.verticalCenter: parent.verticalCenter
                text: button.text
                color: button.lit || button.danger ? button.ink : Theme.onStage
                font: metrics.font
            }
            Icon {
                visible: button.trailingIcon.length > 0
                anchors.verticalCenter: parent.verticalCenter
                name: button.trailingIcon
                size: Theme.iconInline
                color: Theme.onStage
            }
        }
    }

    MouseArea {
        id: area
        anchors.fill: parent
        hoverEnabled: true
        acceptedButtons: Qt.LeftButton | Qt.RightButton
        cursorShape: Qt.PointingHandCursor
        onClicked: function (mouse) {
            if (mouse.button === Qt.RightButton)
                button.rightClicked()
            else
                button.clicked()
        }
    }
    activeFocusOnTab: true
    Keys.onReturnPressed: clicked()
    Keys.onEnterPressed: clicked()
    Keys.onSpacePressed: clicked()

    Accessible.role: Accessible.Button
    Accessible.name: text.length > 0 ? text : tip
    Accessible.description: text.length > 0 ? tip : ""
    Accessible.onPressAction: clicked()
    ToolTip.visible: area.containsMouse && (tip.length > 0 || !showsWords)
    ToolTip.text: showsWords || text.length === 0 ? tip : (tip.length > 0 ? text + "\n" + tip : text)
    ToolTip.delay: Theme.tooltipDelay
}
