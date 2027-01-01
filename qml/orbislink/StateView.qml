// SPDX-License-Identifier: AGPL-3.0-or-later
//
// What a content area shows in place of its content (it replaces it, never
// lies over it):
// * "empty"       — the app's mark (the branding picture), a title, one
//                   sentence and the way on (the children: buttons).
// * "error"       — the error icon on its tone, a title, one sentence on
//                   what to check, Try again (a child) and the raw error
//                   under "Details", in mono, folded.
// * "offline"     — the console is not answering: the same, in the warning
//                   tone.
// * "unsupported" — not possible here: the info tone.
// * "loading"     — a spinner and the title ("Reading…"), shown only after
//                   Theme.stateDelay (300 ms), so a quick read does not flash. Lists and grids
//                   show their own skeletons (SkeletonRow, SkeletonTile).
// Lines of `text` that start with "• " are a list (BulletText). The action
// buttons stack, centred, when they do not fit on one line; they are never
// wider than the view.
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

ColumnLayout {
    id: view

    property string kind: "empty"
    property string title: ""
    property string text: ""
    // An icon from Icons.js in place of the kind's own.
    property string iconName: ""
    // The raw error, shown under "Details".
    property string details: ""
    default property alias actions: actionFlow.data

    readonly property bool loading: kind === "loading"
    readonly property bool toned: kind === "error" || kind === "offline" || kind === "unsupported"
    readonly property color tone: kind === "error" ? Theme.error : kind === "offline" ? Theme.warn : Theme.info
    readonly property color toneFill: kind === "error" ? Theme.errorFill : kind === "offline" ? Theme.warnFill : Theme.infoFill
    property bool detailsOpen: false
    // Only the words: a low list has no room for the picture over them.
    property bool brief: false

    spacing: Theme.space3
    opacity: !loading || shown ? 1 : 0
    property bool shown: false
    Timer {
        interval: Theme.stateDelay
        running: view.loading && !view.shown
        onTriggered: view.shown = true
    }
    onLoadingChanged: shown = false

    // The mark of the app, for the empty state (the rendered logo, never
    // redrawn). In a theme with a scene the scene stands here instead, in the
    // free room above the view; with too little of it the mark stays.
    Item {
        id: emblem
        readonly property real room: Math.min(320, height + view.y - Theme.space4)
        Layout.alignment: Qt.AlignHCenter
        visible: view.kind === "empty" && view.iconName.length === 0 && !view.brief
        implicitWidth: Theme.space12 + Theme.space4
        implicitHeight: implicitWidth
        Image {
            anchors.fill: parent
            visible: scene.status !== Loader.Ready
            source: "qrc:/icons/app/128.png"
            sourceSize.width: parent.width
            sourceSize.height: parent.height
            fillMode: Image.PreserveAspectFit
        }
        SceneSlot {
            id: scene
            wanted: emblem.room >= 200
            anchors.bottom: parent.bottom
            anchors.horizontalCenter: parent.horizontalCenter
            width: Math.round(height * 1.25)
            height: emblem.room
        }
    }
    // The kind's icon on a disc of its tone.
    Rectangle {
        Layout.alignment: Qt.AlignHCenter
        visible: !view.brief && (view.toned || (view.kind === "empty" && view.iconName.length > 0))
        implicitWidth: Theme.space12 + Theme.space2
        implicitHeight: implicitWidth
        radius: Theme.corner(width)
        color: view.toned ? view.toneFill : Theme.tagFill
        Icon {
            anchors.centerIn: parent
            name: view.iconName.length > 0 ? view.iconName
                : view.kind === "error" ? "circle-x" : view.kind === "offline" ? "warning" : "info"
            size: Theme.iconEmpty
            color: view.toned ? view.tone : Theme.textSecondary
        }
    }
    Spinner {
        Layout.alignment: Qt.AlignHCenter
        visible: view.loading
        running: view.loading && view.visible
        size: Theme.iconEmpty
    }

    Text {
        Layout.fillWidth: true
        Layout.topMargin: view.loading ? 0 : Theme.space1
        visible: view.title.length > 0
        horizontalAlignment: Text.AlignHCenter
        wrapMode: Text.WordWrap
        textFormat: Text.PlainText
        text: view.title
        color: view.loading ? Theme.textSecondary : Theme.textPrimary
        font: view.loading ? Theme.typeBody : Theme.typeDialogTitle
        Accessible.role: view.loading ? Accessible.StaticText : Accessible.Heading
        Accessible.name: text
    }
    BulletText {
        Layout.fillWidth: true
        visible: view.text.length > 0 && !view.loading
        // A list reads from the left; a sentence is centred.
        horizontalAlignment: view.text.indexOf("\n• ") >= 0 ? Text.AlignLeft : Text.AlignHCenter
        text: view.text
        color: Theme.textSecondary
    }

    // The actions: centred on one line; when they do not fit, one under
    // the other, each centred.
    Grid {
        id: actionFlow
        function lineWidth() {
            var sum = 0, n = 0
            for (var i = 0; i < children.length; ++i)
                if (children[i].visible) {
                    sum += children[i].implicitWidth
                    ++n
                }
            return sum + Math.max(0, n - 1) * spacing
        }
        readonly property real oneLine: lineWidth()
        readonly property bool stacked: oneLine > view.width
        columns: stacked ? 1 : Math.max(1, children.length)
        horizontalItemAlignment: Grid.AlignHCenter
        Layout.alignment: Qt.AlignHCenter
        // A subtle button last on the line shows no fill: its right padding
        // would pull the row left of the title's axis, so the row moves right
        // by half of it (a left margin of all of it, centred).
        readonly property real optical: {
            if (stacked)
                return 0
            for (var i = children.length - 1; i >= 0; --i)
                if (children[i].visible)
                    return children[i].subtle === true ? children[i].rightPadding : 0
            return 0
        }
        Layout.leftMargin: optical
        Layout.topMargin: oneLine > 0 ? Theme.space1 : -Theme.space3
        Layout.preferredHeight: oneLine > 0 ? implicitHeight : 0
        // Not hidden when it has no button to show: an item reads its
        // children's visibility through its own, and would never come back.
        visible: !view.loading
        spacing: Theme.space2
        Component.onCompleted: {
            for (var i = 0; i < children.length; ++i)
                if ("maximumWidth" in children[i])
                    children[i].maximumWidth = Qt.binding(function () { return view.width })
        }
    }

    // The raw error, folded under "Details".
    StyledButton {
        Layout.alignment: Qt.AlignHCenter
        visible: view.details.length > 0 && !view.loading
        subtle: true
        chip: true
        iconName: view.detailsOpen ? "chevron-down" : "chevron-right"
        text: qsTr("Details")
        Accessible.description: view.detailsOpen ? qsTr("Shown") : qsTr("Hidden")
        onClicked: view.detailsOpen = !view.detailsOpen
    }
    Rectangle {
        Layout.fillWidth: true
        visible: view.detailsOpen && view.details.length > 0 && !view.loading
        implicitHeight: detailsText.implicitHeight + 2 * Theme.space3
        radius: Theme.radiusRow
        color: Theme.surfaceSunken
        border.width: Theme.hairline
        border.color: Theme.strokeSubtle
        TextEdit {
            id: detailsText
            anchors.fill: parent
            anchors.margins: Theme.space3
            readOnly: true
            selectByMouse: true
            wrapMode: TextEdit.WrapAnywhere
            textFormat: TextEdit.PlainText
            text: view.details
            color: Theme.textSecondary
            selectionColor: Theme.accentSubtle
            selectedTextColor: Theme.textPrimary
            font: Theme.typeMonoSmall
        }
    }
}
