// SPDX-License-Identifier: AGPL-3.0-or-later
//
// A saved console, as a card (Plate "raised"; the console in use selected,
// with its glow).
//
// From the top: the kind (PS4 / PS5) as the title, with the jailbreak's tag
// beside it (its padlock alone when the head is short; left out on the
// console in use when even that would cut the account's name, which the
// page's subtitle and the toolbar's chip name anyway), and on the right the account chip (on the console in use) or
// "Use this console" and the trash (on the others), then "⋯"; the name and
// the address in mono; one status row from the one state table
// (Theme.stateIcon / stateWord); what to check and why Files is off, when
// there is something to say; and at the foot the ways in, on one line of
// 44 px on every card, so the buttons of a row of cards line up:
//
// * The main button, by state: Play, Wake (rest mode), Register this PC (on
//   the console in use, not registered yet) or Cancel (while it connects).
//   Only the card in use has it as the primary, at the large size (44); on
//   the others it is a regular secondary (36), and it makes that console the
//   one in use and connects, in one click.
// * Files (FTP): the file browser only. A console that had FTP keeps the
//   button while its FTP does not answer, disabled, with the reason above.
//
// The console in use is drawn `wide` (the page's full width): the same
// parts, the text on the left and the ways in at the bottom right, with the
// Remote Play quality on the status row and "Change ›" to the launch view
// (quality and account, then Play), and the page's note for it (what to
// check, a failure, the game running) under the status, with its action.
//
// One meaning per gesture: a click on the body of a card that is not in use
// makes that console the one in use (tooltip "Use Sala PS4"); on the card in
// use it only takes the focus, and there Enter or Space does the main button. Forget: the trash arms in place into
// "Forget Sala PS4?" (Esc or 4 s disarm it; Delete on the card arms it too),
// a second click forgets it, and the page offers Undo. "⋯ › Forget this
// console…" arms the same button.
import QtQuick
import QtQuick.Controls.Basic

Item {
    id: card

    // "ready", "standby", "offline" or "unknown", as it comes from the stream.
    property string status: "unknown"
    property bool registered: false
    // It does not answer the network search but has taken a direct
    // connection (some PS4s never answer it): not "not responding" — while
    // its FTP answers, which says it is on; turned off, it is not.
    property bool direct: false
    property bool connecting: false
    property bool searching: false
    // The one-click connection step: "", "checking", "locating" (looking for
    // it at another address) or "waking".
    property string stage: ""
    property bool available: true   // false in a build without Remote Play
    // "ps4", "ps5", or empty when the console never answered — and then no
    // number is made up.
    property string kind: ""
    readonly property bool known: kind === "ps4" || kind === "ps5"
    property string name: ""
    property string address: ""
    // False for the other consoles in the list.
    property bool current: true
    // Whether the console answers on FTP now.
    property bool ftpAvailable: false
    // Lit for a moment, to show where a console that was just registered is.
    property bool spotlight: false
    // The preferred way in: "remoteplay" or "ftp" (chosen when adding it).
    property string startMode: "remoteplay"
    readonly property bool prefersFtp: startMode === "ftp" && ftpAvailable
    // Which jailbreak it runs ("GoldHEN", "etaHEN", "nexHEN", or "HEN": not
    // known which), once asked, and why it is not certain ("" when it is).
    property string jailbreak: ""
    property string jailbreakNote: ""
    // A console known to have FTP (it answered before, or it was added for
    // FTP) keeps its Files button while FTP does not answer, disabled.
    readonly property bool showsFiles: ftpAvailable || jailbreak.length > 0 || startMode === "ftp"
    // The last console cannot be forgotten (AppController::removeConsole).
    property bool forgettable: true
    // The page's full width: text on the left, the ways in at the bottom right.
    property bool wide: false
    // The Remote Play quality the next connection asks for ("1080p · 60 fps").
    property string quality: ""
    // What the page has to say about this console, and the way on from it.
    property string note: ""
    property string noteAction: ""
    property string noteIcon: ""

    // The saved accounts ([{ label, accountId }]), the one Remote Play uses
    // on this console (base64) and the ones registered on it. Only the
    // console in use offers the choice.
    property var accounts: []
    property string account: ""
    property var registeredAccounts: []
    readonly property bool showsAccount: current && available && accounts.length > 0
    readonly property string accountLabel: {
        for (var i = 0; i < accounts.length; ++i)
            if (accounts[i].accountId === account)
                return accounts[i].label.length > 0 ? accounts[i].label : qsTr("Account %1").arg(i + 1)
        return qsTr("Choose an account")
    }
    readonly property string shownName: name.length > 0 ? name : qsTr("Console")

    signal connect()
    signal cancel()
    signal edit()
    // Make this console the one in use, without connecting.
    signal use()
    // Make it the one in use and connect, in one click.
    signal choose()
    signal remove()
    signal openFtp()
    signal details()
    signal prepare()
    signal chooseAccount(string accountId)
    signal manageAccounts()
    // "Change ›": the launch view (quality and account, then Play).
    signal launch()
    signal noteActed()

    // Forget: the first click arms, the second forgets.
    property bool confirmRemoval: false
    function arm() {
        if (!forgettable)
            return
        confirmRemoval = true
        forgetArmed.forceActiveFocus()
    }
    function disarm() {
        if (!confirmRemoval)
            return
        confirmRemoval = false
        card.forceActiveFocus()
    }
    onConfirmRemovalChanged: if (!confirmRemoval && forgetArmed.activeFocus) card.forceActiveFocus()
    Timer {
        running: card.confirmRemoval
        interval: Theme.confirmTimeout
        onTriggered: card.confirmRemoval = false
    }

    readonly property bool busy: connecting || stage.length > 0 || (current && searching)

    // One click, one request: after a click the card takes no other until
    // the console has answered (Remote Play connected or failed, FTP found
    // or not), and at least for a moment, so a double click is one click.
    property bool clickLocked: false
    readonly property bool waitingOnConsole: busy
        || (current && (app.ftpState === "checking" || app.remotePlayState === "checking"))
    readonly property bool cancelReady: !minimumLock.running && current && busy
    function releaseLock() {
        if (!minimumLock.running && !waitingOnConsole)
            clickLocked = false
    }
    onWaitingOnConsoleChanged: releaseLock()
    Timer {
        id: minimumLock
        interval: 1500
        onTriggered: card.releaseLock()
    }
    // Never stuck: whatever happens, the card listens again after a while.
    Timer {
        running: card.clickLocked
        interval: 30000
        onTriggered: card.clickLocked = false
    }

    // The state as one word (Theme's table gives its colour, icon and word).
    readonly property string mood: {
        if (!available) return "off"
        if (busy) return "busy"
        if (status === "offline") return direct && ftpAvailable ? "direct" : "offline"
        if (status === "unknown") return "busy"
        if (current && !registered) return "unregistered"
        if (status === "standby") return "standby"
        return "ready"
    }

    // The state in a few words: the table's word, or the step under way.
    readonly property string statusText: {
        if (current && connecting) return qsTr("Connecting…")
        if (current && stage === "waking") return qsTr("Waking the console…")
        if (current && stage === "checking") return qsTr("Checking the console…")
        if (current && stage === "locating") return qsTr("Looking for it on the network…")
        if (current && searching) return qsTr("Searching for the console…")
        return Theme.stateWord(mood)
    }
    // What to check, when the state calls for it (the console in use has
    // the page's own line for it).
    readonly property string reason: {
        if (!available) return qsTr("This build was made without Remote Play.")
        if (mood === "offline" && !current) return qsTr("Check that it is on and on this network.")
        return ""
    }
    readonly property string filesReason: !showsFiles || ftpAvailable ? ""
        : status === "offline" ? qsTr("Files need the console to answer.")
        : qsTr("Its FTP server does not answer.")

    function runAction(name) {
        if (name === "cancel") {
            // Only from the button, and never as the second half of a
            // double click on the card.
            if (!card.cancelReady)
                return
        } else {
            if (card.clickLocked)
                return
            card.clickLocked = true
            minimumLock.restart()
        }
        switch (name) {
        case "connect": card.connect(); break
        case "cancel": card.cancel(); break
        case "choose": card.choose(); break
        case "ftp": card.openFtp(); break
        }
    }

    // The page sets the width (its grid reflows with the window); this is
    // the plate's natural size.
    implicitWidth: 280
    implicitHeight: neededHeight

    // The body: on a card not in use, it makes that console the one in use.
    readonly property bool usable: !current
    readonly property bool hover: area.containsMouse && usable

    // The card lifts a little under the mouse (Motion Full only).
    transform: Translate {
        y: card.hover && !area.pressed && Theme.motion === "full" ? -Theme.hoverLift : 0
        Behavior on y { NumberAnimation { duration: Theme.normal; easing.type: Easing.BezierSpline; easing.bezierCurve: Theme.ease } }
    }

    // ── The spotlight: a ring in the focus colour, three beats under Motion
    // Full, still while it lasts otherwise.
    FocusRing {
        id: spotlightRing
        anchors.fill: plate
        radius: Theme.around(plate.radius, gap)
        border.color: Theme.selectionEdge
        opacity: card.spotlight && !Theme.loops ? 1 : 0
        SequentialAnimation {
            running: card.spotlight && Theme.loops
            loops: Theme.pulseBeatsMax
            onStopped: spotlightRing.opacity = 0
            NumberAnimation { target: spotlightRing; property: "opacity"; from: 0; to: 1; duration: Theme.pulseBeat / 2 }
            NumberAnimation { target: spotlightRing; property: "opacity"; to: Theme.pulseDimOpacity; duration: Theme.pulseBeat / 2 }
        }
    }

    // The console in use: the selection fill and edge, and its glow.
    Plate {
        id: plate
        anchors.fill: parent
        hoverable: card.usable
        selected: card.current && card.available
        glow: selected
    }

    MouseArea {
        id: area
        anchors.fill: parent
        hoverEnabled: true
        cursorShape: card.usable ? Qt.PointingHandCursor : Qt.ArrowCursor
        onClicked: card.press()
        Accessible.role: Accessible.Button
        Accessible.name: card.shownName + ", " + card.statusText
        Accessible.description: card.usable ? useTip.text : ""
        Accessible.onPressAction: card.press()
        ToolTip {
            id: useTip
            // Under the pointer, as a tooltip of the whole card.
            x: Math.round(area.mouseX)
            y: Math.round(area.mouseY) + Theme.space5
            // Not over one of the card's own buttons, which say their own.
            visible: card.hover && !card.confirmRemoval && !mainButton.hovered && !filesButton.hovered
                     && !useButton.hovered && !trash.hovered && !moreButton.hovered
            delay: Theme.tooltipDelay
            text: qsTr("Use %1").arg(card.shownName)
            margins: Theme.space3
            padding: Theme.space2
            leftPadding: Theme.space3
            rightPadding: Theme.space3
            contentItem: Text {
                textFormat: Text.PlainText
                text: useTip.text
                color: Theme.textPrimary
                font: Theme.typeCaption
            }
            background: Plate {
                level: "overlay"
                radius: Theme.radiusRow
            }
        }
    }
    // The account menu under another control (the launch view's chip).
    function openAccountMenu(at) { accountMenu.openFrom(at) }
    function press() {
        card.forceActiveFocus()
        if (card.usable)
            card.use()
    }
    // The keyboard: on the card in use, the main button; elsewhere, as a click.
    function activate() {
        if (card.current) {
            if (mainButton.enabled)
                card.mainAction()
        } else {
            card.press()
        }
    }
    activeFocusOnTab: true
    Keys.onReturnPressed: card.activate()
    Keys.onEnterPressed: card.activate()
    Keys.onSpacePressed: card.activate()
    Keys.onDeletePressed: card.arm()
    Keys.onEscapePressed: (event) => {
        event.accepted = card.confirmRemoval
        card.disarm()
    }
    FocusRing {
        anchors.fill: plate
        radius: Theme.around(plate.radius, gap)
        visible: card.activeFocus
    }

    readonly property int pad: Theme.cardPadding
    readonly property real inner: width - 2 * pad

    // The height the content needs: the body from the top, the foot from the
    // bottom, a gap between. The page gives every card of a row the tallest.
    readonly property real neededHeight: beside
        ? Math.ceil(pad + Math.max(body.height, kindLabel.height + Theme.space4 + foot.height) + pad)
        : Math.ceil(pad + body.height + Theme.space4 + foot.height + pad)
    // A wide card has the ways in beside the text while the text keeps a
    // useful line; on a narrow page they go under it, as on the others.
    readonly property bool beside: wide && inner - foot.natural - Theme.space6 >= 2 * Theme.fieldNameWidth
    // The text's column: beside the ways in on a wide card.
    readonly property real textWidth: beside ? inner - foot.width - Theme.space6 : inner
    readonly property bool showsQuality: current && available && quality.length > 0
    // One line height for the status row: the Change chip's when it is there.
    readonly property int statusLine: showsQuality ? Theme.chipHeight : Theme.tagHeight

    // ── Head: the kind, the jailbreak always beside it, and the card's own
    // buttons on the right.
    readonly property real kindWidth: Math.ceil(kindLabel.implicitWidth)
    readonly property string henName: jailbreak.length > 0 ? jailbreak : "HEN"
    // The tag with its name, measured apart (Tag's own sizes).
    readonly property real henFullWidth: 12 + Theme.space1 + Math.ceil(henMetrics.advanceWidth) + 2 * Theme.space2 + 2
    TextMetrics {
        id: henMetrics
        font.family: Theme.fontSans
        font.pixelSize: Theme.typeCaption.pixelSize
        font.weight: Font.DemiBold
        text: card.henName
    }
    // The least the right-hand buttons need: the account's name whole, or
    // the tick, the trash and "⋯"; armed, the question with the console's name.
    readonly property real accountNatural: Math.ceil(accountMetrics.advanceWidth) + 2 * Theme.space3
                                           + 2 * (Theme.iconInline + Theme.space2)
    readonly property real actionsMin: moreButton.width
        + (confirmRemoval ? forgetArmed.fullWidth + Theme.space1
           : (showsAccount ? accountNatural + Theme.space1 : 0)
             + (registerAgain.visible ? registerAgain.width + Theme.space1 : 0)
             + (!current ? Theme.chipHeight + trash.width + 2 * Theme.space1 : 0))
    // Short of room, the tag folds to its padlock before a button shrinks.
    readonly property real henRoom: inner - kindWidth - Theme.space2 - Theme.space3 - actionsMin
    readonly property bool henFolded: henRoom < henFullWidth
    readonly property bool showsHen: ftpAvailable && henRoom >= 12 + 2 * Theme.space2 + 2
    // The room the right-hand buttons have, after the kind and the tag.
    readonly property real actionsRoom: inner - kindWidth - Theme.space3
                                        - (henTag.visible ? henTag.width + Theme.space2 : 0)

    Item {
        id: body
        x: card.pad
        y: card.pad
        width: card.inner
        height: Math.ceil(noteButton.visible ? noteButton.y + noteButton.height
                          : reasonText.visible ? reasonText.y + reasonText.height : statusRow.y + statusRow.height)

        Text {
            id: kindLabel
            textFormat: Text.PlainText
            text: card.known ? card.kind.toUpperCase() : qsTr("Console")
            color: Theme.textPrimary
            font: Theme.typeConsoleKind
        }
        Tag {
            id: henTag
            visible: card.showsHen
            // Whole pixels: the kind's width and height are fractional.
            x: card.kindWidth + Theme.space2
            y: Math.round((kindLabel.height - height) / 2)
            text: card.henFolded ? "" : card.henName
            tone: "brass"
            Accessible.name: card.henName
            HoverHandler { id: henHover }
            ToolTip.visible: henHover.hovered
            ToolTip.delay: Theme.tooltipDelay
            ToolTip.text: (card.henFolded ? card.henName + "\n" : "")
                          + qsTr("This console has a jailbreak: its FTP server answers, so files and "
                                 + "packages can be sent to it.")
                          + (card.jailbreakNote.length > 0 ? "\n" + card.jailbreakNote : "")
        }

        Row {
            id: actions
            x: parent.width - width
            y: Math.round((kindLabel.height - height) / 2)
            spacing: Theme.space1

            // The account Remote Play goes in with, on the console in use.
            StyledButton {
                id: accountChip
                visible: card.showsAccount && !card.confirmRemoval
                chip: true
                subtle: true
                opensMenu: true
                // The person icon when the name has its room (measured apart:
                // the button's width depends on its icon).
                iconName: card.accountNatural <= maximumWidth ? "user" : ""
                TextMetrics { id: accountMetrics; font: Theme.typeChipAsIs; text: card.accountLabel }
                asIs: true
                text: card.accountLabel
                maximumWidth: Math.max(Theme.chipHeight, card.actionsRoom - moreButton.width - actions.spacing
                                       - (registerAgain.visible ? registerAgain.width + actions.spacing : 0))
                ToolTip.visible: hovered && !accountMenu.visible
                ToolTip.delay: Theme.tooltipDelay
                ToolTip.text: card.accountLabel + "\n" + qsTr("The PSN account Remote Play uses on this console")
                Accessible.description: qsTr("The PSN account Remote Play uses on this console")
                onClicked: accountMenu.openFrom(accountChip)

                StyledMenu {
                    id: accountMenu
                    objectName: "accountMenu"
                    Instantiator {
                        model: card.accounts
                        delegate: StyledMenuItem {
                            readonly property bool chosen: modelData.accountId === card.account
                            readonly property bool registeredHere:
                                card.registeredAccounts.indexOf(modelData.accountId) >= 0
                            iconName: chosen ? "check" : "user"
                            text: (modelData.label.length > 0 ? modelData.label : qsTr("Account %1").arg(index + 1))
                                  + (registeredHere ? "" : "  ·  " + qsTr("not registered here"))
                            onTriggered: if (!chosen) card.chooseAccount(modelData.accountId)
                        }
                        onObjectAdded: function (index, object) { accountMenu.insertItem(index, object) }
                        onObjectRemoved: function (index, object) { accountMenu.removeItem(object) }
                    }
                    MenuSeparator {
                        contentItem: Rectangle { implicitHeight: Theme.hairline; color: Theme.divider }
                    }
                    StyledMenuItem {
                        iconName: "users"
                        text: qsTr("Manage accounts…")
                        onTriggered: card.manageAccounts()
                    }
                }
            }
            // Registered already: registering again, in one click as before.
            StyledToolButton {
                id: registerAgain
                visible: card.current && card.available && card.registered && !card.confirmRemoval
                chip: true
                iconName: "link"
                ToolTip.visible: hovered
                ToolTip.delay: Theme.tooltipDelay
                ToolTip.text: qsTr("Register this PC again")
                onClicked: card.edit()
            }
            // On the others: use it, without connecting.
            StyledButton {
                id: useButton
                visible: !card.current && !card.confirmRemoval
                chip: true
                subtle: true
                iconName: "check"
                // The words when there is room, the tick alone otherwise.
                // Measured apart: the button's own width depends on its text.
                readonly property real naturalWithText: Math.ceil(useMetrics.advanceWidth) + Theme.iconInline
                                                        + Theme.space2 + 2 * Theme.space3
                text: naturalWithText + trash.width + moreButton.width + 2 * actions.spacing <= card.actionsRoom
                      ? qsTr("Use this console") : ""
                ToolTip.visible: hovered && text.length === 0
                ToolTip.delay: Theme.tooltipDelay
                ToolTip.text: qsTr("Use this console")
                onClicked: card.press()
                TextMetrics { id: useMetrics; font: Theme.typeChip; text: qsTr("Use this console") }
            }
            StyledToolButton {
                id: trash
                visible: !card.current && !card.confirmRemoval
                chip: true
                iconName: "trash"
                ToolTip.visible: hovered
                ToolTip.delay: Theme.tooltipDelay
                ToolTip.text: qsTr("Forget %1").arg(card.shownName)
                onClicked: card.arm()
            }
            // Armed: the second click forgets.
            StyledButton {
                id: forgetArmed
                objectName: "forgetArmed"
                visible: card.confirmRemoval
                chip: true
                danger: true
                solid: true
                iconName: "trash"
                // The console's name when there is room; the card says it anyway.
                readonly property string question: qsTr("Forget %1?").arg(card.shownName)
                readonly property real fullWidth: Math.ceil(forgetMetrics.advanceWidth) + Theme.iconInline
                                                  + Theme.space2 + 2 * Theme.space3
                TextMetrics { id: forgetMetrics; font: Theme.typeChip; text: forgetArmed.question }
                text: fullWidth <= maximumWidth ? question : qsTr("Forget?")
                Accessible.name: question
                maximumWidth: Math.max(Theme.chipHeight, card.actionsRoom - moreButton.width - actions.spacing)
                onClicked: {
                    card.confirmRemoval = false
                    card.remove()
                }
                Keys.onEscapePressed: card.disarm()
            }
            StyledToolButton {
                id: moreButton
                chip: true
                iconName: "more-horizontal"
                ToolTip.visible: hovered && !moreMenu.visible
                ToolTip.delay: Theme.tooltipDelay
                ToolTip.text: qsTr("More for %1").arg(card.shownName)
                onClicked: moreMenu.openFrom(moreButton)

                StyledMenu {
                    id: moreMenu
                    StyledMenuItem {
                        visible: card.current && card.available
                        height: visible ? implicitHeight : 0
                        iconName: "link"
                        text: card.registered ? qsTr("Register this PC again")
                                              : qsTr("Register this PC on the console")
                        onTriggered: card.edit()
                    }
                    StyledMenuItem {
                        visible: card.current
                        height: visible ? implicitHeight : 0
                        iconName: "sparkles"
                        text: qsTr("Prepare the console…")
                        onTriggered: card.prepare()
                    }
                    StyledMenuItem {
                        iconName: "settings"
                        text: qsTr("Details…")
                        onTriggered: card.details()
                    }
                    StyledMenuItem {
                        visible: card.showsAccount
                        height: visible ? implicitHeight : 0
                        iconName: "users"
                        text: qsTr("Manage accounts…")
                        onTriggered: card.manageAccounts()
                    }
                    MenuSeparator {
                        contentItem: Rectangle { implicitHeight: Theme.hairline; color: Theme.divider }
                    }
                    StyledMenuItem {
                        danger: true
                        enabled: card.forgettable
                        iconName: "trash"
                        text: qsTr("Forget this console…")
                        onTriggered: card.arm()
                    }
                }
            }
        }

        // The name, and the address in mono on the same baseline.
        ElideText {
            id: nameText
            y: Math.ceil(kindLabel.height) + Theme.space1
            width: Math.min(Math.ceil(implicitWidth), card.textWidth - (addressText.visible ? addressText.width + Theme.space2 : 0))
            text: card.shownName
            color: Theme.textPrimary
            font: Theme.typeCardTitle
        }
        Text {
            id: addressText
            textFormat: Text.PlainText
            visible: card.address.length > 0
            anchors.left: nameText.right
            anchors.leftMargin: Theme.space2
            anchors.baseline: nameText.baseline
            text: card.address
            color: Theme.textSecondary
            font: Theme.typeMono
        }

        // One status row: the state's icon and word.
        Flow {
            id: statusRow
            y: Math.ceil(nameText.y + nameText.height) + Theme.space2
            width: card.textWidth
            spacing: Theme.space2
            // The word wraps to a second line in a narrow card rather than
            // being cut; the icon stays on the first line.
            Item {
                id: stateItem
                width: stateGlyph.width + Theme.space2 + stateWord.width
                height: Math.max(card.statusLine, stateWord.y + Math.ceil(stateWord.height))
                Icon {
                    id: stateGlyph
                    y: Math.round((card.statusLine - height) / 2)
                    name: Theme.stateIcon(card.mood)
                    size: Theme.iconInline
                    spinning: card.mood === "busy"
                    color: Theme.stateTone(card.mood)
                }
                Text {
                    id: stateWord
                    textFormat: Text.PlainText
                    x: stateGlyph.width + Theme.space2
                    // Its first line centred the way the quality and the
                    // chip are (natural line height), so they share a baseline.
                    y: Math.round((card.statusLine - implicitHeight / Math.max(1, lineCount)) / 2)
                    width: Math.min(Math.ceil(implicitWidth), card.textWidth - x)
                    text: card.statusText
                    color: Theme.stateText(card.mood)
                    font: Theme.typeBodyStrong
                    wrapMode: Text.Wrap
                    maximumLineCount: 2
                    elide: Text.ElideRight
                }
            }
            // The console in use: the quality the next connection asks for,
            // and the way to change it before playing.
            Text {
                textFormat: Text.PlainText
                // Only between the two: not at the end of a line the quality has left.
                visible: card.showsQuality && stateItem.width + 2 * statusRow.spacing + Math.ceil(implicitWidth)
                                              + Math.ceil(qualityText.implicitWidth) <= statusRow.width
                width: Math.ceil(implicitWidth)
                height: card.statusLine
                verticalAlignment: Text.AlignVCenter
                text: "·"
                color: Theme.textTertiary
                font: Theme.typeBody
            }
            Item {
                visible: card.showsQuality
                width: Math.min(Math.ceil(qualityText.implicitWidth), card.textWidth)
                height: card.statusLine
                ElideText {
                    id: qualityText
                    width: parent.width
                    y: Math.round((parent.height - height) / 2)
                    text: qsTr("Remote Play at %1").arg(card.quality)
                    color: Theme.textSecondary
                    font: Theme.typeBody
                }
            }
            StyledButton {
                id: changeButton
                visible: card.showsQuality
                chip: true
                subtle: true
                link: true
                text: qsTr("Change")
                trailingIcon: "chevron-right"
                maximumWidth: card.textWidth
                ToolTip.visible: hovered
                ToolTip.delay: Theme.tooltipDelay
                ToolTip.text: qsTr("Quality and account, then Play")
                Accessible.description: ToolTip.text
                onClicked: card.launch()
            }
        }

        // What to check, and why Files is off, in the card that needs it:
        // here and not at the foot, so the foot is the same on every card.
        Text {
            id: reasonText
            textFormat: Text.PlainText
            visible: text.length > 0
            y: Math.ceil(statusRow.y + statusRow.height) + Theme.space1
            width: card.textWidth
            text: [card.note, card.reason, card.filesReason].filter(function (s) { return s.length > 0 }).join("\n")
            color: Theme.textSecondary
            font: Theme.typeCaption
            wrapMode: Text.Wrap
            maximumLineCount: 4
            elide: Text.ElideRight
            lineHeightMode: Text.FixedHeight
            lineHeight: Theme.lineCaption
        }
        // The note's way on ("Open the settings").
        StyledButton {
            id: noteButton
            visible: card.noteAction.length > 0 && card.note.length > 0
            y: Math.ceil(reasonText.y + reasonText.height) + Theme.space2
            chip: true
            iconName: card.noteAction.length > 0 ? card.noteIcon : ""
            text: card.noteAction
            maximumWidth: card.textWidth
            onClicked: card.noteActed()
        }
    }

    // ── Foot: the ways in, on one line, or one under the other when they do
    // not fit. Every card's line is 44 px with its buttons centred on it, so
    // the buttons of the cards in a row share their centre and their foot.
    function mainAction() {
        if (!card.current)
            card.runAction("choose")
        else if (mainButton.cancelling)
            card.runAction("cancel")
        else if (card.mood === "unregistered")
            card.edit()
        else
            card.runAction("connect")
    }
    Flow {
        id: foot
        // Beside the text: at the bottom right, the main button last (rightmost).
        readonly property real natural: mainButton.naturalWidth + (filesBox.visible ? spacing + filesButton.naturalWidth : 0)
        x: card.beside ? card.width - card.pad - width : card.pad
        anchors.bottom: parent.bottom
        anchors.bottomMargin: card.pad
        width: card.beside ? Math.min(Math.ceil(natural), Math.floor(card.inner / 2)) : card.inner
        layoutDirection: card.beside ? Qt.RightToLeft : Qt.LeftToRight
        spacing: Theme.space2

        // The console in use: the preferred way in at the large size, the
        // other at the regular one; elsewhere both regular.
        Item {
            id: mainBox
            width: mainButton.width
            height: Theme.controlHeightLarge
            StyledButton {
                id: mainButton
                anchors.verticalCenter: parent.verticalCenter
                readonly property bool cancelling: card.current && card.busy
                readonly property bool lead: card.current && !card.prefersFtp
                maximumWidth: foot.width
                large: lead
                primary: lead && !cancelling && card.available
                text: cancelling ? qsTr("Cancel")
                    : card.mood === "unregistered" ? qsTr("Register this PC")
                    : card.mood === "standby" ? qsTr("Wake")
                    : qsTr("Play")
                iconName: cancelling ? "close"
                        : card.mood === "unregistered" ? "link"
                        : card.mood === "standby" ? "power"
                        : "play"
                enabled: card.available && (cancelling ? card.cancelReady : !card.clickLocked)
                onClicked: card.mainAction()
            }
        }
        Item {
            id: filesBox
            visible: card.showsFiles
            width: filesButton.width
            height: Theme.controlHeightLarge
            StyledButton {
                id: filesButton
                anchors.verticalCenter: parent.verticalCenter
                readonly property bool lead: card.current && card.prefersFtp
                maximumWidth: foot.width
                large: lead
                primary: lead
                text: qsTr("Files (FTP)")
                iconName: "folder"
                enabled: card.ftpAvailable && !card.clickLocked
                ToolTip.visible: hovered
                ToolTip.delay: Theme.tooltipDelay
                ToolTip.text: qsTr("Browse the console's files over FTP, without Remote Play")
                onClicked: card.runAction("ftp")
            }
        }
    }
}
