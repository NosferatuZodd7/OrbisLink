// SPDX-License-Identifier: AGPL-3.0-or-later
//
// What is left to do on the console before NOVA can be sent again, in the
// order it has to be done, on NovaLink's card. The last step is the page's
// button: off until NOVA stopped answering (the console went down for its
// restart).
import QtQuick
import QtQuick.Layouts

Item {
    id: root
    property string action: ""
    property bool available: true
    signal actionClicked()

    readonly property bool restarted: !novaState.answers
    readonly property bool sending: restarted && novaState.name === "busy"
    implicitHeight: grid.y + grid.implicitHeight
    height: implicitHeight

    component Step: RowLayout {
        id: step
        property int number: 1
        property bool done: false
        property string text: ""
        default property alias more: extra.data
        Layout.fillWidth: true
        spacing: Theme.space2
        Rectangle {
            implicitWidth: Theme.tagHeight
            implicitHeight: implicitWidth
            radius: Theme.corner(width)
            color: step.done ? Theme.okFill : Theme.tagFill
            border.width: Theme.hairline
            border.color: step.done ? Theme.ok : Theme.strokeSubtle
            Accessible.role: Accessible.StaticText
            Accessible.name: step.done ? qsTr("Step %1, done").arg(step.number) : qsTr("Step %1").arg(step.number)
            Text {
                textFormat: Text.PlainText
                visible: !step.done
                anchors.centerIn: parent
                text: step.number
                color: Theme.tagText
                font: Theme.typeMonoSmall
            }
            Icon {
                visible: step.done
                anchors.centerIn: parent
                name: "check"
                size: Theme.iconInline
                color: Theme.ok
            }
        }
        RowLayout {
            id: extra
            Layout.fillWidth: false
            visible: children.length > 0
        }
        // Empty too it takes the room: the steps keep their places in both states.
        Text {
            textFormat: Text.PlainText
            objectName: "novaStepText"
            Layout.fillWidth: true
            Layout.fillHeight: true
            // Narrower and wide again, a layout can keep the height of two lines: one is still on the number's.
            verticalAlignment: Text.AlignVCenter
            text: step.text
            color: step.done ? Theme.textSecondary : Theme.textPrimary
            font: Theme.typeBody
            wrapMode: Text.WordWrap
        }
    }

    Rectangle {
        width: parent.width
        height: Theme.hairline
        color: Theme.divider
    }
    GridLayout {
        id: grid
        y: Theme.space3
        width: parent.width
        columns: width < 640 ? 1 : 3
        columnSpacing: Theme.space4
        rowSpacing: Theme.space2
        Step {
            Layout.preferredWidth: 23
            number: 1
            done: root.restarted
            text: qsTr("Restart the console.")
        }
        Step {
            Layout.preferredWidth: 30
            number: 2
            done: root.sending
            text: qsTr("Run the jailbreak again.")
        }
        Step {
            Layout.preferredWidth: 47
            number: 3
            text: root.restarted ? "" : qsTr("once the console is back")
            StyledButton {
                objectName: "novaLastStep"
                primary: true
                enabled: root.available && root.restarted && !nova.busy
                text: root.action
                onClicked: root.actionClicked()
            }
        }
    }
}
