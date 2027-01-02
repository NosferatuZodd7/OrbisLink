// SPDX-License-Identifier: AGPL-3.0-or-later
//
// NOVA on the console in use, for every place that shows it: the page
// (NovaView.qml), the sidebar, the toolbar and the line in Settings. It only
// puts together what the app already reads (the status check and the nova
// controller) and starts nothing on a timer.
import QtQuick

QtObject {
    id: state

    // Only in builds with NOVA: without it there is no page, no entry and no indicator.
    readonly property bool built: typeof nova !== "undefined" && nova !== null && nova.built
    readonly property string address: app.consoleAddress
    readonly property var entry: app.consoles.filter(function (c) { return c.address === address })[0] || ({})
    readonly property string consoleId: entry.hostId || ""
    // Read again whenever a service or the file list's totals change.
    readonly property var details: {
        app.ftpState; app.installerState; app.remotePlayState; app.ftpSpace; app.jailbreaks
        return app.consoleStatusDetails()
    }
    // The console's FTP server (the jailbreak's), where NOVA's files are: where it answered, else the setting.
    readonly property int ftpPort: details.ftpPort || app.settingsMap().ftpPort || 2121

    // From here on not read-only: the layout tester shows the page in each state.
    property string consoleName: entry.name || address
    property string type: entry.type || ""
    // Where NOVA answered (0: it did not).
    property int port: details.novaPort || 0
    property bool paired: built && (nova.pairedConsoles, nova.pairedWith(consoleId, address))
    property bool session: built && address.length > 0 && nova.sessionAddress === address
    // The controller's word for all of it, read again at each of its changes.
    property var panel: built ? (nova.busy, app.consoles,
                                 nova.panel(consoleId, address, port, details.novaRelease || "", details.novaVersion || "",
                                            details.novaReplaceable === true))
                              : ({})
    // What this PC was asked to show and to send, and whether the console's NOVA has yet to start with it.
    property bool spaceOn: built && (nova.busy, nova.functionOn(consoleId, address, false))
    property bool noticesOn: built && (nova.busy, nova.functionOn(consoleId, address, true))
    property bool waits: built && (nova.busy, nova.functionsWait(consoleId, address))
    // What the login with this console says, never another one's.
    property string spaceState: session ? nova.spaceState : ""
    property string noticeState: session ? nova.noticeState : ""
    property var disks: session ? nova.disks : []
    property var granted: session ? nova.grantedScopes : []
    // The console's own sensors, turning it off, and its queue of installs (NovaConsole.qml).
    property string sensorsState: session ? nova.sensorsState : ""
    property var sensors: session ? nova.sensors : ({})
    property string powerState: session ? nova.powerState : ""
    property string installsState: session ? nova.installsState : ""
    property var installs: session ? novaConsole.installs : []
    property bool installsPaused: session && novaConsole.installsPaused
    property bool installsKnown: session && novaConsole.installsKnown
    property bool controlWaits: built && (nova.busy, nova.controlWaits(consoleId, address))
    property bool readsLog: session && nova.capabilities.some(function (c) { return c.id === "diagnostics" && c.usable })
    // What was said last, when it is about this console; and the other console something runs for.
    readonly property string message: built && (nova.message, nova.saidOf(consoleId, address)) ? nova.message : ""
    readonly property bool failedMessage: message.length > 0 && nova.messageIsError
    readonly property string workingOn: panel.workingOn || ""

    readonly property string name: panel.state || "off"
    // The console's NOVA runs, whether or not this PC is logged in to it.
    readonly property bool answers: port > 0 || session
    readonly property string word: name === "on" ? qsTr("connected") : name === "silent" ? qsTr("no answer")
                                 : name === "busy" ? qsTr("working…") : name === "error" ? qsTr("error")
                                 : qsTr("not connected")
    // In the sidebar, where the word has to fit beside the name.
    readonly property string shortWord: name !== "off" ? word
        : answers && !paired ? qsTr("not paired", "NOVA, in the sidebar") : qsTr("offline", "NOVA: not connected, in the sidebar")
    // The sign that goes with the word (StateMark.qml).
    readonly property string mark: name === "on" ? "available" : name === "silent" ? "silent" : name === "busy" ? "checking"
                                 : name === "error" ? "unavailable" : "not-applicable"

    // A version on one line: word joiners at its dots and hyphens.
    function unbroken(version) { return version.replace(/[-.]/g, "\u2060$&\u2060") }

    // Logs in once NOVA answers on a paired console, and writes what waits for it.
    function noticeBridge() {
        if (built)
            nova.noticeBridge(consoleId, address, port, ftpPort)
    }
    onPortChanged: noticeBridge()
    onFtpPortChanged: noticeBridge()
    onAddressChanged: noticeBridge()
    onConsoleIdChanged: noticeBridge()
    Component.onCompleted: noticeBridge()
}
