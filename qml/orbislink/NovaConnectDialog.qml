// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Send NOVA-HEN (NovaController::connectNova, nova/nova_setup.h), experimental:
// the app sends NOVA-HEN's newest release for this console, downloaded and
// checked, or a NOVA ELF the user picks on this PC, to the jailbreak's ELF
// loader and pairs this PC through that loader's connection. It asks once per
// console, with where NOVA comes from, its licence and what the network sees;
// from then on it opens already sending, and closes once NOVA is connected. The
// same dialog asks before "Remove NOVA and forget devices". Only in builds
// with NOVA (ORBISLINK_WITH_NOVA).
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic
import QtQuick.Layouts
import QtQuick.Dialogs

GlassDialog {
    id: dialog
    warns: removing
    size: "medium"
    eyebrow: qsTr("NOVA") + "  ·  " + qsTr("Experimental")
    title: removing ? qsTr("Remove NOVA and forget devices")
         : notices ? qsTr("Pair again for the notices") : qsTr("Send NOVA-HEN")

    property string consoleId: ""
    property string address: ""
    property bool ps5: false
    property int ftpPort: 0
    // "connect", "remove", or "notices": connect, and pair this PC again with the notices permission
    property string mode: "connect"
    // With the two settings that registering for Remote Play with no PIN takes (PrepareDialog.qml).
    property bool remotePlay: false
    // To be let to turn the console off, restart it and use its queue of installs; and, on a PS5, NOVA's toolbox after NOVA.
    property bool control: false
    property bool toolbox: true
    readonly property bool ready: typeof nova !== "undefined" && nova !== null && nova.built
    readonly property bool available: ready && nova.setupAvailable(ps5)
    // A file of the user's, sent instead of the release; "" for the release.
    property string elfFile: ""
    readonly property string elfName: elfFile.length > 0 ? decodeURIComponent(elfFile.split("/").pop()) : ""
    readonly property bool removing: mode === "remove"
    readonly property bool notices: mode === "notices"
    // Once it runs, how it goes takes the place of the explanations: both do not fit a small window.
    readonly property bool explains: removing || !started || !ready || nova.message.length === 0
    property bool started: false
    // This window's explanations were read: its button is the yes that is kept.
    property bool agreed: false
    // Remote Play is on with that console, and NOVA is to be replaced all the same.
    property bool whileInUse: false
    // It could not be told whether a NOVA runs: the next press looks again, and sends nothing.
    readonly property bool unclear: started && novaState.address === address && !novaState.answers
                                    && novaState.panel.action === "check"
    // NOVA runs already: this window has closed, and the code on the console's screen pairs this PC.
    signal pairInstead(int port, bool forNotices)

    // `choosing`: another version or a file, so it waits for its button whatever was said yes to before.
    function start(which, id, consoleAddress, isPs5, port, forRemotePlay, choosing) {
        mode = which
        remotePlay = forRemotePlay === true
        consoleId = id
        address = consoleAddress
        ps5 = isPs5
        ftpPort = port
        elfFile = ""
        started = agreed = whileInUse = control = false
        toolbox = ready && nova.toolboxWanted(id, address)
        open()
        if (available && !removing && choosing !== true && nova.sendAgreed(id, address))
            send()
    }

    // The question about NOVA's settings, also for what the page does with this window closed: answered to the page then.
    signal settingsChosen(string settings)
    function askSettings() { settingsQuestion.open() }
    function answer(settings) {
        if (opened)
            send(settings)
        else
            settingsChosen(settings)
    }

    // Closed in any way: what has not touched the console yet stops, the rest goes on (its text says so).
    onClosed: {
        if (ready)
            nova.cancelSetup()
    }

    // `settings`: which of NOVA's settings stay, once asked ("keep", "saved").
    function send(settings) {
        started = true
        if (removing)
            nova.removeNova(consoleId, address, ftpPort, true, settings || "")
        else
            nova.connectNova(consoleId, address, ftpPort, agreed, elfFile, notices, settings || "", remotePlay,
                             whileInUse, control, toolbox)
    }

    contentItem: GlassDialog.Body {
        // Close together: all of what the button says yes to fits the smallest window, in Portuguese too.
        spacing: dialog.removing ? Theme.space3 : Theme.space2
        Text {
            textFormat: Text.PlainText
            Layout.fillWidth: true
            visible: dialog.explains
            wrapMode: Text.WordWrap
            color: Theme.textSecondary
            font: Theme.typeBody
            lineHeightMode: Text.FixedHeight
            lineHeight: Theme.lineBody
            text: dialog.removing
                  ? qsTr("This deletes the list of paired devices on %1 (this PC, and any phone or TV), turns NOVA's "
                         + "LAN access off and forgets the pairing here. Every device will have to pair again. "
                         + "Restart the console afterwards.").arg(dialog.address)
                  : dialog.elfFile.length > 0
                  ? qsTr("The jailbreak must be running on %1. The app sends the file you choose to its ELF loader "
                         + "(port 9021), and pairs this PC.").arg(dialog.address)
                  : qsTr("The jailbreak must be running on %1. The app downloads NOVA's newest version, sends it "
                         + "and pairs this PC.").arg(dialog.address)
        }
        Text {
            textFormat: Text.PlainText
            Layout.fillWidth: true
            visible: dialog.notices && dialog.explains
            wrapMode: Text.WordWrap
            color: Theme.textSecondary
            font: Theme.typeBody
            lineHeightMode: Text.FixedHeight
            lineHeight: Theme.lineBody
            text: qsTr("The notices need a permission this PC was paired without (NOTIFY_CONSOLE), so it pairs "
                       + "again. The current pairing stays until the new one is complete.")
        }
        Banner {
            visible: !dialog.removing && dialog.elfFile.length > 0
            Layout.fillWidth: true
            Layout.minimumHeight: implicitHeight
            tone: "warn"
            // An account activator by its name says so here: this window is its question.
            readonly property string activator: typeof payloads !== "undefined" && payloads.kindOf(dialog.address) !== "ps4"
                                                ? payloads.activatorNote(dialog.elfName) : ""
            text: qsTr("There is no checksum this app knows for a file you choose: it is sent as it is. Use only a "
                       + "NOVA ELF you built or trust.") + (activator.length > 0 ? "\n\n" + activator : "")
        }
        Text {
            textFormat: Text.PlainText
            Layout.fillWidth: true
            visible: !dialog.removing && dialog.explains && dialog.elfFile.length === 0
            wrapMode: Text.WordWrap
            color: Theme.textSecondary
            font: Theme.typeBody
            lineHeightMode: Text.FixedHeight
            lineHeight: Theme.lineBody
            text: (dialog.ready ? qsTr("Origin: %1").arg(nova.origin) + "  ·  " + qsTr("Licence: %1").arg(nova.licence) + "\n" : "")
                  + qsTr("Not part of OrbisLink. Sent only if its SHA-256 is the one its release gives.")
        }
        // What is sent: the release, or the chosen file's name. Only that name is
        // cut (in the middle, whole in a tooltip).
        RowLayout {
            Layout.fillWidth: true
            visible: !dialog.removing
            spacing: Theme.space3
            ElideText {
                Layout.fillWidth: true
                elide: dialog.elfFile.length > 0 ? Text.ElideMiddle : Text.ElideNone
                wrapMode: dialog.elfFile.length > 0 ? Text.NoWrap : Text.WordWrap
                maximumLineCount: dialog.elfFile.length > 0 ? 1 : 3
                color: dialog.elfFile.length > 0 ? Theme.textPrimary : Theme.textSecondary
                font: dialog.elfFile.length > 0 ? Theme.typeMono : Theme.typeBody
                text: dialog.elfFile.length > 0 ? dialog.elfName : qsTr("NOVA's newest version")
            }
            StyledButton {
                text: qsTr("Choose a file from this PC…")
                iconName: "folder-open"
                maximumWidth: dialog.availableWidth / 2
                enabled: dialog.ready && !nova.busy
                onClicked: elfDialog.open()
            }
        }
        StyledCheck {
            objectName: "novaToolbox"
            Layout.fillWidth: true
            visible: !dialog.removing && !dialog.notices && dialog.explains && dialog.ps5
            text: qsTr("Then send its toolbox too: installs that go on with this PC turned off. Never beside another HEN.")
            checked: dialog.toolbox
            onToggled: dialog.toolbox = checked
        }
        StyledCheck {
            objectName: "novaControl"
            Layout.fillWidth: true
            visible: !dialog.removing && !dialog.notices && dialog.explains
            text: qsTr("Let this PC turn the console off, restart it and install on it. A code on the TV confirms it.")
            checked: dialog.control
            onToggled: dialog.control = checked
        }
        EngravedRule {
            Layout.fillWidth: true
            visible: !dialog.removing
        }
        // The consent: what it means, given by the button.
        Text {
            id: consent
            textFormat: Text.PlainText
            Layout.fillWidth: true
            visible: !dialog.removing && dialog.explains
            wrapMode: Text.WordWrap
            color: Theme.textSecondary
            font: Theme.typeBody
            lineHeightMode: Text.FixedHeight
            lineHeight: Theme.lineBody
            text: qsTr("The app turns on NOVA's access over the local network. Its traffic is not encrypted: anyone on "
                       + "the same network can watch it. Use it only on your home network.")
                  + (dialog.remotePlay ? " " + qsTr("It also turns on two of NOVA's settings: pairing by a code on the TV, and "
                                                    + "registering for Remote Play.") : "")
                  + (dialog.elfFile.length > 0 ? "" : "\n" + qsTr("Press Send to agree: asked once per console, newer versions included."))
        }
        // How it went: a failure on its tone, progress as a line.
        Banner {
            visible: dialog.started && dialog.ready && nova.messageIsError && nova.message.length > 0
            Layout.fillWidth: true
            Layout.minimumHeight: implicitHeight
            tone: "error"
            text: dialog.ready ? nova.message : ""
        }
        Text {
            textFormat: Text.PlainText
            Layout.fillWidth: true
            visible: dialog.started && dialog.ready && !nova.messageIsError && text.length > 0
            wrapMode: Text.Wrap
            color: Theme.textPrimary
            font: Theme.typeBody
            text: dialog.ready ? nova.message : ""
        }
    }

    footer: GlassDialog.Footer {
        StyledButton {
            id: closeButton
            objectName: "novaClose"
            text: dialog.started && dialog.ready && !nova.cancellable ? qsTr("Close") : qsTr("Cancel")
            focus: dialog.removing
            onClicked: dialog.close()
        }
        StyledButton {
            visible: !dialog.removing
            objectName: "novaSend"
            text: dialog.unclear ? qsTr("Check again") : qsTr("Send")
            iconName: dialog.unclear ? "refresh" : "link"
            primary: true
            enabled: dialog.available && !nova.busy
            onClicked: {
                if (dialog.unclear)
                    return nova.refresh(dialog.consoleId, dialog.address, 0)
                dialog.agreed = dialog.agreed || dialog.explains
                dialog.send()
            }
        }
        StyledButton {
            visible: dialog.removing
            text: qsTr("Remove")
            danger: true
            solid: true
            enabled: dialog.ready && !nova.busy && !(dialog.started && !nova.messageIsError)
            onClicked: dialog.send()
        }
    }

    Connections {
        target: dialog.ready ? nova : null
        // Connected: nothing is left to read or press here (Main.qml says it).
        function onSetupEnded(message, error) {
            if (dialog.opened && dialog.started && !dialog.removing && !error)
                dialog.close()
        }
        // What the page started, and not this window, is the page's to ask about (NovaView.qml).
        function onSettingsAsked(functions) {
            if (dialog.opened && dialog.started && !functions)
                dialog.askSettings()
        }
        function onReplaceAsked() {
            if (dialog.opened && dialog.started)
                replaceQuestion.open()
        }
        function onRunsAlready(port, forNotices) {
            if (!dialog.opened)
                return
            dialog.close()
            dialog.pairInstead(port, forNotices)
        }
    }
    ConfirmDialog {
        id: settingsQuestion
        objectName: "novaSettingsQuestion"
        parent: dialog.parent // it finds no window by itself while the dialog around it is closed
        heading: qsTr("NOVA's settings changed")
        body: qsTr("NOVA's settings are not the ones last saved. Keep the ones there now, or bring the saved ones back?")
        otherText: qsTr("Bring back the saved ones")
        confirmText: qsTr("Keep these")
        onConfirmed: dialog.answer("keep")
        onOtherChosen: dialog.answer("saved")
    }

    ConfirmDialog {
        id: replaceQuestion
        objectName: "novaReplaceQuestion"
        heading: qsTr("Replace NOVA while Remote Play is on?")
        body: qsTr("The NOVA that runs closes, and the newer one starts in its place a few seconds later. Remote Play does not go "
                   + "through NOVA, but replacing it during a session has not been tried on a console.")
        confirmText: qsTr("Replace NOVA")
        onConfirmed: {
            dialog.whileInUse = true
            dialog.send()
        }
    }

    FileDialog {
        id: elfDialog
        title: qsTr("The NOVA file to send")
        fileMode: FileDialog.OpenFile
        nameFilters: [qsTr("NOVA (*.elf)"), qsTr("All files (*)")]
        onAccepted: dialog.elfFile = selectedFile.toString()
    }
}
