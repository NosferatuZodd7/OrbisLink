// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Controller profiles, above the key map: named layouts of the physical
// controller's buttons (and, when asked, of the keyboard's keys too).
// Picking one puts its buttons in use; changes made in the map while it is
// in use are kept in it. The keyboard map stays as it is unless the profile
// carries one.
//
// One row: the list and what can be done with it. Naming (a new profile, or
// renaming) opens a field in place of the buttons, instead of a dialog over
// the dialog.
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

ColumnLayout {
    id: profiles
    spacing: Theme.space2

    readonly property bool hasApp: typeof app !== "undefined" && app !== null
    readonly property var list: hasApp ? app.controllerProfiles : []
    readonly property string current: hasApp ? app.controllerProfile : ""
    // "": just the list; "new" or "rename": the name field is open.
    property string naming: ""
    property string notice: ""

    // The combo's entries: "no profile" first, then each by name.
    readonly property var names: {
        var entries = [qsTr("No profile")]
        for (var i = 0; i < list.length; ++i)
            entries.push(list[i].name)
        return entries
    }
    readonly property bool currentHasKeyboard: {
        for (var i = 0; i < list.length; ++i)
            if (list[i].name === current)
                return list[i].keyboard
        return false
    }

    function startNaming(kind) {
        notice = ""
        naming = kind
        nameField.text = kind === "rename" ? current : ""
        withKeyboard.checked = false
        nameField.forceActiveFocus()
        nameField.selectAll()
    }

    function finishNaming() {
        var name = nameField.text.trim()
        if (name.length === 0) {
            notice = qsTr("Give the profile a name.")
            return
        }
        var done = naming === "rename" ? app.renameControllerProfile(current, name)
                                       : app.createControllerProfile(name, withKeyboard.checked)
        if (!done) {
            notice = qsTr("There is already a profile called \"%1\".").arg(name)
            return
        }
        notice = naming === "rename" ? qsTr("Profile renamed.")
                                     : qsTr("Saved as \"%1\". Changes to the buttons are kept in it.").arg(name)
        naming = ""
    }

    // One 36 px line that wraps when the dialog is narrow (a longer
    // language): the label, the picker or the name field, then the buttons.
    Flow {
        Layout.fillWidth: true
        spacing: Theme.space2

        Row {
            height: Theme.controlHeight
            spacing: Theme.space2
            Icon {
                anchors.verticalCenter: parent.verticalCenter
                name: "gamepad"
                size: Theme.iconControl
                color: Theme.textSecondary
            }
            Text {
                textFormat: Text.PlainText
                anchors.verticalCenter: parent.verticalCenter
                width: Math.ceil(implicitWidth)
                text: qsTr("Profile")
                color: Theme.textSecondary
                font: Theme.marks ? Theme.typeLabelAsIs : Theme.typeBody
            }
        }

        StyledCombo {
            id: picker
            visible: profiles.naming.length === 0
            width: Theme.listRowWidth / 2
            model: profiles.names
            currentIndex: Math.max(0, profiles.names.indexOf(profiles.current))
            Accessible.name: qsTr("Controller profile")
            onActivated: function (index) {
                profiles.notice = ""
                app.useControllerProfile(index === 0 ? "" : profiles.names[index])
            }
        }

        StyledField {
            id: nameField
            visible: profiles.naming.length > 0
            width: Theme.listRowWidth / 2
            placeholderText: qsTr("Profile name")
            maximumLength: 40
            onAccepted: profiles.finishNaming()
            Keys.onEscapePressed: function (event) {
                profiles.naming = ""
                event.accepted = true
            }
        }
        StyledCheck {
            id: withKeyboard
            visible: profiles.naming === "new"
            height: Theme.controlHeight
            text: qsTr("Keyboard keys too")
        }

        // Naming.
        StyledButton {
            visible: profiles.naming.length > 0
            primary: true
            text: profiles.naming === "rename" ? qsTr("Rename") : qsTr("Save")
            onClicked: profiles.finishNaming()
        }
        StyledButton {
            visible: profiles.naming.length > 0
            text: qsTr("Cancel")
            onClicked: { profiles.naming = ""; profiles.notice = "" }
        }

        // Managing.
        StyledButton {
            visible: profiles.naming.length === 0
            iconName: "plus"
            text: qsTr("Save as…")
            ToolTip.visible: hovered
            ToolTip.delay: Theme.tooltipDelay
            ToolTip.text: qsTr("Keep the buttons in use as a new profile")
            onClicked: profiles.startNaming("new")
        }
        StyledButton {
            visible: profiles.naming.length === 0 && profiles.current.length > 0
            iconName: "pencil"
            text: qsTr("Rename…")
            onClicked: profiles.startNaming("rename")
        }
        StyledButton {
            visible: profiles.naming.length === 0
            iconName: "rotate-ccw"
            text: qsTr("Defaults")
            ToolTip.visible: hovered
            ToolTip.delay: Theme.tooltipDelay
            ToolTip.text: profiles.currentHasKeyboard
                          ? qsTr("Put the default buttons and keys back in this profile")
                          : qsTr("Put the default controller buttons back")
            onClicked: {
                profiles.notice = ""
                app.restoreControllerDefaults()
            }
        }
        StyledButton {
            visible: profiles.naming.length === 0 && profiles.current.length > 0
            danger: true
            text: qsTr("Delete")
            ToolTip.visible: hovered
            ToolTip.delay: Theme.tooltipDelay
            ToolTip.text: qsTr("Delete this profile; the buttons in use stay as they are")
            onClicked: {
                var gone = profiles.current
                if (app.deleteControllerProfile(gone))
                    profiles.notice = qsTr("Profile \"%1\" deleted.").arg(gone)
            }
        }
    }

    Text {
        textFormat: Text.PlainText
        visible: profiles.notice.length > 0
        Layout.fillWidth: true
        wrapMode: Text.WordWrap
        text: profiles.notice
        color: Theme.textSecondary
        font: Theme.typeCaption
        lineHeightMode: Text.FixedHeight
        lineHeight: Theme.lineCaption
    }
}
