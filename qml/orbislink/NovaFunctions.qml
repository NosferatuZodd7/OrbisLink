// SPDX-License-Identifier: AGPL-3.0-or-later
//
// What a paired NOVA does for this app, on the NOVA card of ConsoleStatus.qml
// (NOVA builds): the free space of the console's disks, and the notices on its
// screen. Each says why it is not there: this NOVA lacks it, it is turned off
// on the console, or this PC lacks the permission.
//
// The free space is asked for as this opens, after every login ("Check again")
// and once a minute while it is open; never while it is hidden. A number is
// only shown while it is at most that old.
import QtQuick
import QtQuick.Controls.Basic

Column {
    id: root

    property string consoleId: ""
    property string address: ""
    property int port: 0
    // The console's NOVA answered and this PC is logged in to it.
    readonly property bool session: nova.sessionAddress.length > 0 && nova.sessionAddress === address
    readonly property bool noticesOn: (nova.pairedConsoles, nova.noticesOn(consoleId, address))
    // Paired without the notices permission, as far as this PC knows, and no NOVA running to ask.
    readonly property bool canLoadAgain: port === 0 && (nova.pairedConsoles, !nova.noticesGranted(consoleId, address))

    readonly property color errorText: Theme.light ? Qt.darker(Theme.error, 1.3) : Theme.error

    // The switch needs a new pairing: with the NOVA that runs, or loading it again.
    signal pairAgain()
    signal loadAgain()

    spacing: 6

    function readDisks(fresh) {
        if (visible && session)
            nova.readDisks(consoleId, address, port, fresh)
    }
    onVisibleChanged: readDisks(true)
    Component.onCompleted: readDisks(true)
    Connections {
        target: nova
        function onLoggedIn() { root.readDisks(true) }
    }
    Timer {
        interval: 60000
        repeat: true
        running: root.visible && root.session
        onTriggered: root.readDisks(false)
    }

    function diskName(disk) {
        return disk === "internal" ? qsTr("Internal disk") : disk === "external" ? qsTr("External disk")
             : qsTr("USB drive (%1)").arg(disk)
    }
    function sizeText(bytes) {
        return bytes >= 1073741824 ? qsTr("%1 GB").arg((bytes / 1073741824).toFixed(1))
                                   : qsTr("%1 MB").arg(Math.floor(bytes / 1048576))
    }
    // An empty USB port is no news: it has no line.
    readonly property var disks: nova.disks.filter(function (d) {
        return d.state !== "absent" || d.disk.substr(0, 3) !== "usb"
    })

    // A name in its column and what there is to say beside it, as the card's own rows.
    component Line: Item {
        property alias label: name.text
        property alias value: said.text
        property bool failed: false
        width: root.width
        height: Math.max(name.height, said.height)
        Text {
            id: name
            x: 17
            width: 110
            color: Theme.textSecondary
            font.pixelSize: Theme.fontSmall
            wrapMode: Text.Wrap
        }
        Text {
            id: said
            x: 137
            width: parent.width - x
            color: parent.failed ? root.errorText : Theme.text
            font.pixelSize: Theme.fontSmall
            wrapMode: Text.Wrap
            textFormat: Text.PlainText
        }
    }

    Repeater {
        model: root.session ? root.disks : []
        delegate: Line {
            required property var modelData
            objectName: "novaDisk"
            label: root.diskName(modelData.disk)
            failed: modelData.state === "failed"
            value: modelData.state === "space"
                   ? qsTr("%1 free of %2").arg(root.sizeText(modelData.free)).arg(root.sizeText(modelData.total))
                   : modelData.state === "absent" ? qsTr("not available") : qsTr("could not be read")
        }
    }
    // Instead of the disks: why there are none.
    Line {
        objectName: "novaSpace"
        visible: root.session && root.disks.length === 0
        label: qsTr("Free space")
        failed: nova.disksFailed
        value: nova.spaceState !== "ready" ? nova.spaceNote
             : nova.disksFailed ? qsTr("could not be read") : qsTr("Reading…")
    }

    StyledCheck {
        id: noticesSwitch
        objectName: "novaNotices"
        width: root.width
        enabled: !nova.busy && (root.noticesOn || root.canLoadAgain
                 || (root.session && (nova.noticeState === "ready" || nova.noticeState === "refused")))
        text: qsTr("Tell me on the console's screen when a transfer or an install made here ends")
        checked: root.noticesOn
        onToggled: {
            var wanted = checked
            // It shows what is saved, whatever comes of the click.
            checked = Qt.binding(function () { return root.noticesOn })
            if (!wanted || (root.session && nova.noticeState === "ready"))
                nova.setNotices(root.consoleId, root.address, wanted)
            else if (root.session)
                root.pairAgain()
            else
                root.loadAgain()
        }
    }
    Text {
        objectName: "novaNoticeNote"
        width: root.width
        wrapMode: Text.WordWrap
        color: Theme.textSecondary
        font.pixelSize: 11
        text: root.session && nova.noticeNote.length > 0 ? nova.noticeNote
              : !root.session && !root.noticesOn && !root.canLoadAgain
              ? qsTr("This PC is not logged in to NOVA now, so this cannot be turned on.")
              : qsTr("A short fixed sentence, with no name of a game, a file, an account or a console. Anyone who sees "
                     + "the TV, a recording or a broadcast sees it too.")
    }
    Row {
        visible: root.noticesOn && root.session && nova.noticeState === "ready"
        spacing: 8
        StyledButton {
            id: testButton
            objectName: "novaTestNotice"
            chip: true
            enabled: !nova.sendingNotice
            text: qsTr("Send a test notice")
            onClicked: nova.sendTestNotice(root.consoleId, root.address, root.port)
        }
        Text {
            objectName: "novaNoticeResult"
            anchors.verticalCenter: parent.verticalCenter
            width: root.width - testButton.width - parent.spacing
            wrapMode: Text.WordWrap
            color: nova.noticeMessageIsError ? root.errorText : Theme.textSecondary
            font.pixelSize: 11
            text: nova.noticeMessage
            Accessible.role: Accessible.AlertMessage
            Accessible.name: text
        }
    }
}
