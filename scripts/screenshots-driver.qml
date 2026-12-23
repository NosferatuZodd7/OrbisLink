// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Only for scripts/screenshots.sh, never built into the app: the script
// copies qml/orbislink, adds this file as ShotDriver.qml inside Main.qml's
// window and starts the app on the copy (ORBISLINK_QML_DIR).
//
//   --shot-size 1920x1080   the window's size
//   --shot-scene <name>     one of `scenes` below
//
// A scene does what a click would: it calls the function or signal the
// control calls, on the page's own objects, with what the app's models hold.
// It never makes up what a dialog shows. Main.qml's ids (window, toast,
// settingsDialog, …) are in reach from here; the objects inside the pages
// are found by the name of their QML file.
import QtQuick

Item {
    id: driver
    visible: false

    function argument(name) {
        var all = Qt.application.arguments
        var at = all.indexOf(name)
        return at >= 0 && at + 1 < all.length ? all[at + 1] : ""
    }
    readonly property string scene: argument("--shot-scene")

    // ───────────────────────────── finding the pages' objects
    function isObject(value) {
        return value !== null && value !== undefined && typeof value === "object"
            && String(value).indexOf("(0x") > 0
    }
    // Whether `object` was made from <type>.qml (or is the C++ class of that name).
    function isA(object, type) {
        var text = String(object)
        return text.indexOf(type + "_QMLTYPE_") === 0 || text.indexOf(type + "(") === 0
    }
    function partsOf(object) {
        var out = []
        function list(values) {
            if (values === null || values === undefined || typeof values.length !== "number")
                return
            for (var i = 0; i < values.length; ++i)
                if (isObject(values[i]))
                    out.push(values[i])
        }
        list(object.data)            // an item's children and what it holds (dialogs, menus)
        list(object.contentData)     // the same of a dialog, a menu or the window
        var single = ["contentItem", "item", "header", "footer"]
        for (var i = 0; i < single.length; ++i)
            if (isObject(object[single[i]]))
                out.push(object[single[i]])
        return out
    }
    // Every object under `from` (the window without it) that `test` accepts.
    function all(test, from) {
        var found = [], seen = {}
        var accepts = typeof test === "string" ? function (o) { return driver.isA(o, test) } : test
        function walk(object) {
            var key = String(object)
            if (seen[key])
                return
            seen[key] = true
            if (accepts(object))
                found.push(object)
            var parts = driver.partsOf(object)
            for (var i = 0; i < parts.length; ++i)
                walk(parts[i])
        }
        walk(from || window)
        return found
    }
    function discSettings(platform) {
        first(function (o) { return driver.isA(o, "GameCard") && o.game.platform === platform }).open()
        first("ClassicSettings").openSettings()
    }
    function first(test, from) {
        var found = all(test, from)
        if (found.length === 0)
            throw new Error("nothing matches " + test)
        return found[0]
    }
    function named(name, from) {
        return first(function (o) { return o.objectName === name }, from)
    }
    // The first of them on screen.
    function shown(test, from) {
        var found = all(test, from)
        for (var i = 0; i < found.length; ++i)
            if (found[i].visible === true)
                return found[i]
        throw new Error("nothing on screen matches " + test + " (" + found.length + " off screen)")
    }

    // A button, pressed: `onClicked` runs as from a click.
    function press(test, from) { shown(test, from).clicked() }
    function iconButton(icon) {
        return function (o) { return o.iconName === icon && typeof o.clicked === "function" }
    }
    // The library's page, and one of its places opened by its id.
    function library() { return first("ShelfView") }
    function openPlace(id) {
        for (var i = 0; i < shelf.count; ++i)
            if (shelf.card(i).id === id)
                return library().activate(i, 0)
        throw new Error("no place called " + id)
    }
    // By what a page has and not by its type: a page with members of its own
    // (Personalisation) is of another type's name.
    function settingsPage() {
        return shown(function (o) { return o.eyebrow !== undefined && o.subtitle !== undefined
                                           && o.contentHeight !== undefined }, settingsDialog)
    }
    function toEnd(scroll) { scroll.contentItem.contentY = Math.max(0, scroll.contentHeight - scroll.height) }
    // The console's status, in the settings' first page, where NOVA's buttons are.
    function consoleStatus() { return first("ConsoleStatus", settingsDialog) }

    // ───────────────────────────── the scenes
    // Each is a list of pauses (ms after the step before) and steps.
    readonly property var scenes: ({
        // The first-run wizard's second and third steps (--demo-wizard opens it).
        "wizard-2": [1200, function () { firstRunWizard.next() }],
        "wizard-3": [1200, function () { firstRunWizard.next(); firstRunWizard.next() }],

        // The consoles' page.
        "add-console": [1500, function () { first("AddConsoleCard").add() }],
        "console-menu": [2500, function () {
            var chip = first("ConsoleChip")
            named("consolePicker", chip).popup(0, chip.height + 6)
        }],
        "account-menu": [2500, function () {
            var menu = named("accountMenu", first("ConsoleCard"))
            menu.popup(menu.parent, 0, menu.parent.height + 4)
        }],
        // The card's Remote Play button: with two accounts and none chosen it
        // asks which; with --demo-stream it goes into a session with no console.
        "connect": [2500, function () { first("ConsoleCard").connect() }],
        // "Change ›" on the card in use: Remote Play's launch view.
        "launch": [2500, function () { first("ConsoleCard").launch() }],
        "rest-mode": [2500, function () { first("ConsoleCard").connect() }, 2500, function () {
            named("restDialog", first("StreamArea")).ask(stream)
        }],
        "login-pin": [2500, function () {
            first(function (o) { return o.incorrect !== undefined && o.asker !== undefined },
                  first("StreamArea")).open()
        }],
        // The keys' dialog (--demo-keys opens it at 1.5 s), at its end.
        "keys-end": [2300, function () {
            var at = first("KeyboardMap")
            while (at && at.contentHeight === undefined)
                at = at.parent
            at.contentY = Math.max(0, at.contentHeight - at.height)
        }],
        "send-to-tv": [2500, function () { named("sendToTvItem").triggered() }],
        // The FTP button of a console whose FTP does not answer.
        "open-files": [3000, function () { app.openFiles() }],

        // The transfers.
        "queue": [1500, function () { app.showPanel("queue") }],
        "drop-disc": [3000, function () { app.addPaths([games.games[0].path], 0) }],
        "delete-file": [3000, function () { press(iconButton("trash"), first("FtpBrowser")) }],
        "move-to": [3000, function () {
            first("FtpFolderPicker").openFor("/data/pkg/App-de-Exemplo.pkg", "App-de-Exemplo.pkg",
                                             app.ftpPath, false)
        }],
        "make-folder": [3000, function () { app.ftpMakeDirectory("Exemplos") }],

        // The games.
        "game-details": [2500, function () { first("GameCard").open() }],
        // A disc's own settings, over its details: a PS2's, and a PS1's.
        "game-settings": [2500, function () { discSettings("ps2") }],
        "game-settings-ps1": [2500, function () { discSettings("ps1") }],
        // A long paste with a line that is refused: Done stays clear of it, with why.
        "game-settings-lines": [2500, function () {
            discSettings("ps2")
            var lines = first(function (o) { return o.placeholderText === "--option=value" })
            lines.forceActiveFocus()
            lines.text = new Array(30).fill("--example=1").join("\n") + "\n" + new Array(200).fill("not an option").join(" ")
            lines.cursorPosition = lines.text.length
            press(function (o) { return o.text === "Done" || o.text === "Concluído" }, first("ClassicSettings"))
        }],
        "captures": [2500, function () { first("TabBar", first("GamesView")).currentIndex = 2 }],
        "library-place": [4000, function () { openPlace("console-library") }],
        "library-details": [4000, function () { openPlace("console-library") },
                            3000, function () { library().activate(1, 0) }],
        "installed-details": [4000, function () { openPlace("console-installed") },
                              3000, function () { library().activate(0, 0) }],
        "cheats": [4000, function () { openPlace("console-installed") },
                   3000, function () { library().run("cheats", 0) }],
        "archive-password": [4000, function () { openPlace("preset-downloads") }, 3000, function () {
            for (var i = 0; i < shelf.count; ++i)
                if (shelf.card(i).archiveLocked)
                    return library().run("extractOnly", i)
            throw new Error("no archive with a password in Downloads")
        }],
        "organise": [4000, function () { openPlace("preset-downloads") }, 3000, function () {
            if (!shelf.canOrganize)
                throw new Error("this place cannot be organised")
            library().organize()
        }],
        "places": [4000, function () { library().managePlaces() }],

        // The store's and the payloads' dialogs and the menu of a file's row.
        "store-shared-id": [2500, function () {
            store.replaceAsked({ titleId: "PPSA99001", name: "Aplicação de Exemplo", installedAs: "folder",
                                 path: "/nothing.zip" })
        }],
        "store-stores": [3000, function () { named("storesDialog", first("StoreView")).open() }],
        // An app picked by hand: beside the list, or in a dialog on a narrow page.
        "store-details": [12000, function () { first("StoreView").pick(store.apps[store.apps.length - 1].titleId) }],
        "payloads-send": [3000, function () { named("pcPayloadDialog", first("PayloadsView")).open() }],
        "payloads-order": [3500, function () { press(iconButton("list-ordered"), first("PayloadsView")) }],
        "payloads-menu": [3500, function () { press(iconButton("more-horizontal"), first("PayloadsView")) }],
        "payloads-delete": [3500, function () {
            named("payloadDelete", first("PayloadsView")).ask(payloads.folders[0].files[0])
        }],

        // The saves.
        "saves-decrypted": [3000, function () { all("StyledTab", first("SavesView"))[1].clicked() }],
        // Saves picked: the bar of what to do with them; one owner chosen
        // (its segment while the owners fit the row, else the accounts' menu).
        "saves-picked": [5000, function () { var v = first("SavesView"); v.pickAll(v.shown.slice(0, 3)) }],
        "saves-accounts": [5000, function () {
            var v = first("SavesView"), tabs = named("ownerTabs", v)
            if (tabs.visible)
                tabs.choose(1)
            else
                press(function (o) { return o.iconName === "users" && typeof o.clicked === "function" }, v)
        }],
        "save-details": [5000, function () { press(iconButton("info"), first("SavesView")) }],
        "prepare-save": [3000, function () { all("StyledTab", first("SavesView"))[1].clicked() },
                         3000, function () {
            var panel = first("DecryptedSavesPanel")
            if (panel.items.length === 0)
                throw new Error("no decrypted save")
            first("PrepareSaveDialog", panel).ask(panel.items[0])
        }],

        // ShadowMountPlus's page (testing builds), tab by tab.
        "shadowmount-1": [2500, function () { first("ShadowMountView").tab = 1 }],
        "shadowmount-2": [2500, function () { first("ShadowMountView").tab = 2 }],

        // The settings (--demo-settings-section opens the page).
        "settings-end": [1500, function () { toEnd(settingsPage()) }],
        "colour": [1500, function () { toEnd(settingsPage()) }, 500, function () {
            // The last colour (Text): the first ones are above the page's end.
            var swatches = all(function (o) { return isA(o, "QQuickMouseArea") && o.parent
                                                     && o.parent.shown !== undefined }, settingsPage())
            swatches[swatches.length - 1].clicked(null)
        }],
        "nova-pair": [3500, function () {
            var status = consoleStatus()
            if (!status.novaPairable || status.novaPaired)
                throw new Error("no NOVA Bridge to pair with")
            first("NovaPairDialog", status).start(status.consoleId, status.address, status.novaPort)
        }],
        "nova-connect": [3500, function () {
            var status = consoleStatus()
            if (!status.hasNova || !nova.built || status.novaPaired)
                throw new Error("Connect NOVA is not offered")
            first("NovaConnectDialog", status).start("connect", status.consoleId, status.address,
                                                     status.ps5, status.ftpPort)
        }],
        // The shared components, one of each, over the window (ComponentSheet.qml,
        // copied beside this file from scripts/screenshots-components.qml).
        "components": [1500, function () {
            var sheet = Qt.createComponent("ComponentSheet.qml")
            if (sheet.status !== Component.Ready)
                throw new Error(sheet.errorString())
            sheet.createObject(window.contentItem)
        }],
        // The shared patterns and the state views (PatternSheet.qml, from
        // scripts/screenshots-patterns.qml).
        "patterns": [1500, function () { patternSheet("patterns") }],
        "states": [1500, function () { patternSheet("states") }],
        // The console's log (--demo-log opens the diagnostics at 1.8 s).
        "klog": [2400, function () { diagnosticsDialog.tab = 1 }]
    })

    function patternSheet(part) {
        var sheet = Qt.createComponent("PatternSheet.qml")
        if (sheet.status !== Component.Ready)
            throw new Error(sheet.errorString())
        sheet.createObject(window.contentItem, { part: part })
    }

    property var steps: []
    function advance() {
        var step = steps.shift()
        try {
            step()
        } catch (error) {
            console.error("shot driver: scene " + scene + " failed: " + error)
        }
        if (steps.length > 0) {
            clock.interval = steps.shift()
            clock.start()
        } else {
            // The script keeps a picture only when its scene got this far first.
            console.error("shot scene: " + scene + " done")
        }
    }
    Timer { id: clock; onTriggered: driver.advance() }

    Component.onCompleted: {
        // A picture shows end states, never a dialog mid fade-in: the
        // interface's Motion Off (after Main.qml's own binding has run; the
        // backdrop keeps its saved rate).
        Qt.callLater(function () { Theme.motion = "off" })
        var size = argument("--shot-size").split("x")
        if (size.length === 2) {
            window.width = parseInt(size[0])
            window.height = parseInt(size[1])
        }
        if (scene.length === 0)
            return
        if (!scenes[scene]) {
            console.error("shot driver: no scene called " + scene)
            return
        }
        steps = scenes[scene].slice()
        clock.interval = steps.shift()
        clock.start()
    }
}
