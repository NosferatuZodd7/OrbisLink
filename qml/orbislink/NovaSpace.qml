// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The free space of the console's disks, as its NOVA says it, on NOVA's page:
// for each one what is free, of how much, and a bar of how full it is.
//
// It is followed (NovaController::watchDisks) while this is on the screen,
// never while the page or its window is hidden. A reading changes the numbers
// in place: every disk's line is the same object all along, as high as before
// it had numbers. Only a USB drive's line comes and goes, with the drive.
import QtQuick

Column {
    id: root

    // The window can be seen: else nothing moves.
    property bool awake: true
    spacing: Theme.space3

    // The page shows what is read with it somewhere else (NovaConsole.qml), whether or not this is there to be seen.
    property bool alsoShown: false
    readonly property bool onScreen: (alsoShown || (visible && novaState.spaceOn)) && novaState.session
                                     && Window.visibility !== Window.Hidden && Window.visibility !== Window.Minimized
    function follow() {
        if (onScreen)
            nova.watchDisks(novaState.consoleId, novaState.address, novaState.port)
        else
            nova.stopDisks()
    }
    onOnScreenChanged: follow()
    Component.onCompleted: follow()
    Component.onDestruction: nova.stopDisks()
    Connections {
        target: novaState
        function onConsoleIdChanged() { root.follow() }
        function onPortChanged() { root.follow() }
    }

    readonly property bool ready: novaState.session && novaState.spaceState === "ready"
    // No number yet: the first reading, or shown again after a while.
    readonly property bool reading: ready && novaState.disks.length === 0
    // Only with Motion on Full does a number or a line move to its place.
    readonly property bool motion: Theme.motion === "full" && awake
    readonly property var numberLocale: Qt.locale(qsTr("en_US", "the locale numbers are written in: pt_PT in Portuguese"))

    function diskName(disk) {
        return disk === "internal" ? qsTr("Internal disk") : disk === "external" ? qsTr("External disk")
             : qsTr("USB drive (%1)").arg(disk)
    }
    function sizeText(bytes) {
        return bytes >= 1073741824 ? qsTr("%1 GB").arg(Number(bytes / 1073741824).toLocaleString(numberLocale, "f", 1))
                                   : qsTr("%1 MB").arg(Math.floor(bytes / 1048576))
    }
    function diskRow(disk) {
        const rows = novaState.disks
        for (let i = 0; i < rows.length; ++i)
            if (rows[i].disk === disk)
                return rows[i]
        return null
    }

    // The first reading: a block where a text will be.
    component Block: Rectangle {
        height: Theme.space2
        radius: Theme.corner(height)
        color: Theme.trackFill
    }

    Repeater {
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
            readonly property bool measured: said === "space"
            readonly property real used: measured && total > 0 ? Math.max(0, Math.min(1, 1 - free / total)) : 0
            readonly property string label: root.diskName(modelData)
            readonly property string value: measured
                ? qsTr("%1 free of %2").arg(root.sizeText(free)).arg(root.sizeText(total))
                : said === "absent" ? qsTr("not available") : said === "failed" ? qsTr("could not be read")
                : reading ? qsTr("reading…") : qsTr("no reading")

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
                NumberAnimation { duration: Theme.slow; easing.type: Easing.BezierSpline; easing.bezierCurve: Theme.ease }
            }
            Behavior on total {
                enabled: place.moves
                NumberAnimation { duration: Theme.slow; easing.type: Easing.BezierSpline; easing.bezierCurve: Theme.ease }
            }

            // A drive plugged in or taken out opens and closes its line.
            property real shown: there ? 1 : 0
            Behavior on shown {
                enabled: root.motion
                NumberAnimation { duration: Theme.normal; easing.type: Easing.BezierSpline; easing.bezierCurve: Theme.ease }
            }
            visible: shown > 0
            opacity: shown
            clip: shown < 1
            width: root.width
            height: (note.visible ? note.y + note.height : bar.y + bar.height) * shown

            Accessible.role: Accessible.StaticText
            Accessible.name: label + ": " + value
            Icon {
                id: glyph
                y: Math.round((Theme.lineHeading - height) / 2)
                name: place.index < 2 ? "hard-drive" : "usb"
                size: Theme.iconControl
                color: Theme.textSecondary
            }
            Text {
                id: name
                textFormat: Text.PlainText
                x: glyph.width + Theme.space2
                width: Math.max(0, of.x - (figure.visible ? figure.width + Theme.space1 : 0) - Theme.space2 - x)
                anchors.baseline: figure.baseline
                text: place.label
                color: Theme.textPrimary
                font: Theme.typeBody
                elide: Text.ElideRight
            }
            Text {
                id: figure
                textFormat: Text.PlainText
                visible: place.measured
                x: of.x - width - Theme.space1
                text: root.sizeText(place.free)
                color: Theme.textPrimary
                font: Theme.typeHeading
            }
            Text {
                id: of
                textFormat: Text.PlainText
                visible: !place.reading
                x: parent.width - width
                anchors.baseline: figure.baseline
                text: place.measured ? qsTr("free of %1").arg(root.sizeText(place.total)) : place.value
                color: place.said === "failed" ? Theme.errorText : Theme.textSecondary
                font: Theme.typeCaption
            }
            Item {
                id: bar
                y: Theme.lineHeading + Theme.space1
                width: parent.width
                height: Theme.lineCaption
                ProgressTrack {
                    visible: place.measured
                    anchors.fill: parent
                    value: place.used
                    valueText: qsTr("%1% full").arg(Math.round(place.used * 100))
                    fill: place.used > 0.9 ? Theme.warn : Theme.progressFill
                }
                // No number: dashes for a bar, told from an empty disk's.
                Item {
                    objectName: "novaDashes"
                    visible: !place.measured && !place.reading
                    anchors.fill: parent
                    Repeater {
                        id: dashes
                        model: Math.floor((bar.width + Theme.space2) / (2 * Theme.space2))
                        Rectangle {
                            required property int index
                            // From one edge to the other.
                            x: Math.round(index * (bar.width - width) / Math.max(1, dashes.count - 1))
                            y: Math.round((parent.height - height) / 2)
                            width: Theme.space2
                            height: 2
                            radius: Theme.corner(height)
                            color: Theme.strokeControl
                        }
                    }
                }
            }
            Item {
                objectName: "novaSkeleton"
                visible: place.reading
                width: parent.width
                height: bar.y + bar.height
                Block { x: parent.width - width; y: Math.round((Theme.lineHeading - height) / 2); width: Math.min(160, parent.width / 2) }
                Block { y: bar.y + Math.round((bar.height - height) / 2); width: parent.width }
            }
            Text {
                id: note
                textFormat: Text.PlainText
                objectName: "novaPs4Note"
                visible: novaState.type === "ps4" && place.index === 0
                y: bar.y + bar.height + Theme.space1
                width: parent.width
                wrapMode: Text.WordWrap
                color: Theme.textSecondary
                font: Theme.typeCaption
                text: qsTr("The PS4's storage screen does not count the files in /data, so it may show more free space.")
            }
        }
    }
}
