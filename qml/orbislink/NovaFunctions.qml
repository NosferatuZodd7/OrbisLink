// SPDX-License-Identifier: AGPL-3.0-or-later
//
// What a paired NOVA does for this app, on the NOVA card of ConsoleStatus.qml
// (NOVA builds): the free space of the console's disks, and the notices on its
// screen. Each says why it is not there: this NOVA lacks it, it is turned off
// on the console, or this PC lacks the permission.
//
// The free space is followed (NovaController::watchDisks) while this is on the
// screen, never while it or its window is hidden. A reading changes the
// numbers in place: every disk's line is the same object all along.
import QtQuick
import QtQuick.Controls.Basic

Column {
    id: root

    property string consoleId: ""
    property string address: ""
    property int port: 0
    property bool ps4: false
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

    readonly property bool onScreen: visible && session && Window.visibility !== Window.Hidden
                                     && Window.visibility !== Window.Minimized
    function follow() {
        if (onScreen)
            nova.watchDisks(consoleId, address, port)
        else
            nova.stopDisks()
    }
    onOnScreenChanged: follow()
    onConsoleIdChanged: follow()
    onPortChanged: follow()
    Component.onCompleted: follow()
    Component.onDestruction: nova.stopDisks()

    // No number yet: the first reading, or shown again after a while.
    readonly property bool reading: session && nova.spaceState === "ready" && nova.disks.length === 0
    // The app's only setting for less motion is the background's: with a still background, nothing moves here either.
    readonly property bool motion: Theme.orbit ? app.backgroundAnimation === "on" : app.backgroundMotion
    // The disks' lines, for the console's status: the same numbers at every moment.
    readonly property var lines: {
        var out = []
        for (var i = 0; i < places.count; ++i)
            if (places.itemAt(i))
                out.push(places.itemAt(i))
        return out
    }
    readonly property bool hasNumbers: lines.some(function (place) { return place.hasNumber })

    function diskName(disk) {
        return disk === "internal" ? qsTr("Internal disk") : disk === "external" ? qsTr("External disk")
             : qsTr("USB drive (%1)").arg(disk)
    }
    function sizeText(bytes) {
        return bytes >= 1073741824 ? qsTr("%1 GB").arg((bytes / 1073741824).toFixed(1))
                                   : qsTr("%1 MB").arg(Math.floor(bytes / 1048576))
    }
    function diskRow(disk) {
        var rows = nova.disks
        for (var i = 0; i < rows.length; ++i)
            if (rows[i].disk === disk)
                return rows[i]
        return null
    }

    // A name in its column and what there is to say beside it, as the card's own rows.
    component Line: Item {
        property alias label: name.text
        property alias value: said.text
        property bool failed: false
        width: root.width
        height: Math.max(name.height, said.height)
        Text {
            id: name
            textFormat: Text.PlainText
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

    Column {
        width: root.width
        visible: root.session && nova.spaceState === "ready"
        Repeater {
            id: places
            // NOVA's names for the places a disk can be in (protocol::kDiskNames).
            model: ["internal", "external", "usb0", "usb1", "usb2", "usb3", "usb4", "usb5", "usb6", "usb7"]
            delegate: Item {
                id: place
                objectName: "novaDisk"
                required property string modelData
                required property int index
                readonly property var row: root.diskRow(modelData)
                // An empty USB port is no news: it has no line.
                readonly property bool there: index < 2 || (row !== null && row.state !== "absent")
                readonly property bool reading: root.reading && index < 2
                // What its words are about; they stay while it leaves.
                property string said: ""
                property real free: 0
                property real total: 0
                // Only a number that takes another one's place moves.
                property bool moves: false
                readonly property string label: root.diskName(modelData)
                readonly property string value: said === "space"
                    ? qsTr("%1 free of %2").arg(root.sizeText(free)).arg(root.sizeText(total))
                    : said === "absent" ? qsTr("not available") : said === "failed" ? qsTr("could not be read") : " "

                readonly property bool hasNumber: root.session && there && said === "space"
                // Its number in one sentence, as long as it is on the screen ("" without one).
                readonly property string sentence: said !== "space" ? ""
                    : index === 0 ? qsTr("%1 on the internal disk").arg(value)
                    : index === 1 ? qsTr("%1 on the external disk").arg(value)
                                  : qsTr("%1 on the USB drive (%2)").arg(value).arg(modelData)

                function take() {
                    if (row === null) {
                        said = ""
                    } else if (index < 2 || row.state !== "absent") {
                        moves = root.motion && shown === 1 && said === "space" && row.state === "space"
                        said = row.state
                        free = row.free || 0
                        total = row.total || 0
                    }
                }
                onRowChanged: take()
                Component.onCompleted: take()
                Behavior on free {
                    enabled: place.moves
                    NumberAnimation { duration: Theme.slow; easing.type: Theme.easeOut }
                }
                Behavior on total {
                    enabled: place.moves
                    NumberAnimation { duration: Theme.slow; easing.type: Theme.easeOut }
                }

                // A drive plugged in or taken out opens and closes its line.
                property real shown: there ? 1 : 0
                Behavior on shown {
                    enabled: root.motion
                    NumberAnimation { duration: Theme.normal; easing.type: Theme.easeOut }
                }
                visible: shown > 0
                opacity: shown
                clip: shown < 1
                width: root.width
                height: (words.y + words.height) * shown
                Column {
                    id: words
                    y: place.index > 0 ? root.spacing : 0
                    width: parent.width
                    spacing: 2
                    Line {
                        id: line
                        opacity: place.reading ? 0 : 1
                        label: place.label
                        value: place.value
                        failed: place.said === "failed"
                    }
                    Text {
                        textFormat: Text.PlainText
                        objectName: "novaPs4Note"
                        visible: root.ps4 && place.index === 0 && (place.reading || place.said === "space")
                        x: 137
                        width: parent.width - x
                        wrapMode: Text.WordWrap
                        color: Theme.textSecondary
                        font.pixelSize: 11
                        text: qsTr("The PS4's storage screen does not count the files in /data, so it may show more free space.")
                    }
                }
                // The first reading: the same line, with blocks where its words will be.
                SkeletonRow {
                    objectName: "novaSkeleton"
                    visible: place.reading
                    y: words.y
                    width: parent.width
                    height: line.height
                    valueX: 137
                    delay: place.index * 80
                    Accessible.role: Accessible.StaticText
                    Accessible.name: qsTr("%1: reading…").arg(place.label)
                }
            }
        }
    }
    // Instead of the disks: why there are none.
    Line {
        objectName: "novaSpace"
        visible: root.session && nova.spaceState !== "ready"
        label: qsTr("Free space")
        value: nova.spaceNote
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
        textFormat: Text.PlainText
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
            textFormat: Text.PlainText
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
