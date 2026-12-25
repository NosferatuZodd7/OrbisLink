// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Adding a console to the list: those answering on the network show up by
// themselves, and one that does not (another subnet, blocked discovery) is typed by hand.
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic
import QtQuick.Layouts

GlassDialog {
    id: dialog

    title: qsTr("Add console")
    eyebrow: qsTr("Network")

    readonly property bool hasStream: typeof stream !== "undefined" && stream !== null
    readonly property bool searching: hasStream && stream.scanning
    // Not read-only: the layout check fills it in.
    property var found: hasStream ? stream.scanResults : []

    function alreadyListed(address) {
        var items = app.consoles
        for (var i = 0; i < items.length; ++i)
            if (items[i].address === address)
                return true
        return false
    }

    // False when opened from the settings: adding a console there does not
    // switch to it.
    property bool selectAfterAdd: true

    function add(name, address, kind) {
        app.addConsole(name, address, kind || "", selectAfterAdd,
                       startBox.currentIndex === 1 ? "ftp" : "remoteplay")
        dialog.close()
    }

    // Before the fade-in, so it opens on "Searching…" and not on "No console answered".
    onAboutToShow: {
        consoleNameField.text = ""
        addressInput.text = ""
        startBox.currentIndex = 0
        if (hasStream)
            stream.scanNetwork()
    }

    // No button row at the bottom: the ✕ in the header closes it, and each
    // way of adding has its own button.
    contentItem: GlassDialog.Body {
        spacing: Theme.space2

        // ── On the network: the consoles that answered, in one well.
        RowLayout {
            Layout.fillWidth: true
            spacing: Theme.space2
            Eyebrow {
                Layout.fillWidth: true
                text: qsTr("On the network")
            }
            StyledButton {
                visible: dialog.hasStream
                enabled: !dialog.searching
                chip: true
                subtle: true
                iconName: dialog.searching ? "loader" : "refresh"
                text: dialog.searching ? qsTr("Searching…") : qsTr("Search again")
                onClicked: stream.scanNetwork()
            }
        }

        Plate {
            Layout.fillWidth: true
            level: "sunken"
            implicitHeight: foundColumn.implicitHeight + 2 * Theme.space1

            ColumnLayout {
                id: foundColumn
                x: Theme.space1
                y: Theme.space1
                width: parent.width - 2 * Theme.space1
                spacing: 0

                // While the search runs and nothing has answered yet: the shape of the
                // rows about to appear, with a shine running across them.
                Repeater {
                    model: dialog.searching && dialog.found.length === 0 ? 2 : 0
                    SkeletonRow {
                        Layout.fillWidth: true
                        flat: true
                        delay: index * Theme.fast
                    }
                }

                Text {
                    textFormat: Text.PlainText
                    Layout.fillWidth: true
                    Layout.margins: Theme.rowPadding
                    visible: !dialog.searching && dialog.found.length === 0
                    wrapMode: Text.WordWrap
                    color: Theme.textSecondary
                    font: Theme.typeBody
                    text: !dialog.hasStream
                          ? qsTr("This build has no Remote Play, so it can't search the network. Type "
                                 + "the address below.")
                          : qsTr("No console answered. Check that it's on, on the same network, with "
                                 + "Remote Play enabled or its FTP server running — or type the address below.")
                }

                Repeater {
                    model: dialog.found

                    ListRow {
                        id: line
                        readonly property bool listed: dialog.alreadyListed(modelData.address)
                        Layout.fillWidth: true
                        title: modelData.name.length > 0 ? modelData.name : modelData.address
                        meta: modelData.address + "  ·  "
                              + (modelData.state === "ftp" ? qsTr("its FTP server answered (Remote Play did not)")
                                 : modelData.state === "standby" ? qsTr("in rest mode")
                                 : qsTr("ready"))
                        // The kind; found by its FTP server alone, it may not say which it is.
                        leading: Tag {
                            mono: true
                            text: modelData.kind === "ps5" ? "PS5" : modelData.kind === "ps4" ? "PS4" : "FTP"
                        }
                        onActivated: if (!listed) dialog.add(modelData.name, modelData.address, modelData.kind || "")
                        StyledButton {
                            chip: true
                            text: line.listed ? qsTr("Already added") : qsTr("Add")
                            iconName: line.listed ? "check" : "plus"
                            enabled: !line.listed
                            onClicked: dialog.add(modelData.name, modelData.address, modelData.kind || "")
                        }
                    }
                }
            }
        }

        // ── By hand: for a console that does not answer the search.
        Eyebrow {
            Layout.topMargin: Theme.space3
            text: qsTr("By hand")
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: Theme.space2
            StyledField {
                id: consoleNameField
                Layout.preferredWidth: Theme.fieldNameWidth
                placeholderText: qsTr("Name (optional)")
            }
            StyledField {
                id: addressInput
                Layout.fillWidth: true
                mono: true
                placeholderText: qsTr("IP address, e.g. 192.0.2.50")
                onAccepted: if (text.trim().length > 0) dialog.add(consoleNameField.text, text)
            }
            StyledButton {
                text: qsTr("Add")
                iconName: "plus"
                enabled: addressInput.text.trim().length > 0
                onClicked: dialog.add(consoleNameField.text, addressInput.text)
            }
        }

        // What a click on the new console's card will start, whichever way it
        // is added above.
        EngravedRule {
            Layout.fillWidth: true
            Layout.topMargin: Theme.space3
            Layout.bottomMargin: Theme.space1
        }
        RowLayout {
            Layout.fillWidth: true
            spacing: Theme.space4
            Text {
                textFormat: Text.PlainText
                text: qsTr("Start with")
                color: Theme.textPrimary
                font: Theme.typeLabel
            }
            StyledCombo {
                id: startBox
                Layout.fillWidth: true
                model: [qsTr("Remote Play (with FTP and the installer)"), qsTr("FTP only")]
            }
        }
        Text {
            textFormat: Text.PlainText
            visible: startBox.currentIndex === 1
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            text: qsTr("FTP only works on a console with an FTP server running (a jailbreak: "
                       + "GoldHEN on the PS4, etaHEN on the PS5). Without it, the console starts "
                       + "with Remote Play.")
            color: Theme.textSecondary
            font: Theme.typeCaption
        }
    }
}
