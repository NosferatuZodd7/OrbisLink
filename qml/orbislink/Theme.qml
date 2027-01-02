// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The application's colours, shapes, type and motion, in one place: the
// Orbis look, in its themes. The values themselves are data, in Tokens.mjs;
// this singleton holds one property per token and fills them from there, so
// switching the theme at runtime redraws everything bound to them.
//
// The saved theme names (settings.json) keep their meaning:
//   "dark"           Graphite: neutral graphite panes over a still graphite
//                    backdrop (the default).
//   "glass"          Glass: clearer panes over the room, recoloured in the
//                    logo's colours.
//   "light"          Light: white panes over lavender paper.
//   "orbit-indigo"   Orbit · Indigo: the panes over the Orbit scene.
//   "orbit-graphite" Orbit · Graphite: graphite panes over the scene in grey.
//   "tactical"       Tactical: amber lines on black, square, in capitals.
//   "ember"          Ember: warm charcoal by a bonfire drawn with letters.
//   "bloom"          Bloom: the same by a rose drawn with letters.
//
// Materials, back to front: the backdrop, then the chrome (sidebar, toolbar)
// and the content pane, translucent; everything inside a pane is solid
// (raised cards, sunken wells); menus and dialogs float on top with a shadow.
// Never translucent on translucent. One sans (Figtree) for everything and a
// monospace for what is copied or compared: addresses, ports, sizes.
//
// Only the backdrop files, Main.applySystemFrame, the theme switcher and
// Settings → Appearance read the theme's name; every other file uses tokens.
pragma Singleton
import QtQuick
import "Orbit.mjs" as Orbit
import "Tokens.mjs" as Tokens

QtObject {
    id: theme

    // A name of Tokens.THEMES.
    property string name: "dark"
    readonly property bool light: name === "light"
    readonly property bool glass: name === "glass"
    readonly property bool orbit: name.indexOf("orbit-") === 0
    // The Orbit scene's palette (Orbit.mjs PALETTES): what OrbitBackground draws with.
    readonly property var orbitPalette: Orbit.PALETTES[name === "orbit-indigo" ? "indigo" : "graphite"]
    // What GlassBackground shows: "graphite-still", "room", "paper",
    // "hexfield", "ember-still", "bloom-still", or the Orbit scene ("orbit-indigo",
    // "orbit-graphite").
    property string backdropKind: "graphite-still"
    // Its picture (the Orbit themes draw a scene instead).
    readonly property url backdropPicture: pictureOf(backdropKind)
    function pictureOf(kind) {
        return kind === "room" ? "qrc:/icons/room-orbis.jpg"
             : kind === "paper" ? "qrc:/icons/paper-light.jpg"
             : kind === "hexfield" ? "qrc:/icons/hexfield.png"
             : kind === "ember-still" || kind === "bloom-still" ? "qrc:/icons/" + kind + ".jpg"
             : "qrc:/icons/graphite-still.jpg"
    }
    // Another theme's tokens, for the previews in Settings.
    function tokensOf(which) { return Tokens.resolve(which) }

    // The GlassDialogs open now, the one on top last (GlassDialog keeps it).
    property var openDialogs: []

    // ── Set by Main.qml
    // "full", "reduced" or "off": the one Motion setting (saved as
    // background_animation "on", "reduced", "off").
    property string motion: "full"
    // Drawn by the CPU (QT_QUICK_BACKEND=software): translucency stays,
    // the Orbit scene is held to the Reduced rate.
    property bool software: false
    property real dpr: 1
    // One device pixel: the width of every border and divider, so at 150 %
    // it stays sharp instead of a blurred 1.5.
    readonly property real hairline: Math.max(1, Math.floor(dpr * strokeWidth)) / dpr

    // ── Backdrop and surfaces
    property color backdropBase
    property color backdropDeep
    property color surfaceBase
    property real surfaceBaseOpacity: 1
    property color surfaceChrome
    property real surfaceChromeOpacity: 1
    property color surfaceContent
    property real surfaceContentOpacity: 1
    property color surfaceRaised
    property color surfaceSunken
    property color surfaceOverlay
    property real surfaceOverlayOpacity: 1
    property color surfaceDialog
    property real surfaceDialogOpacity: 1
    property color scrim

    // ── The Remote Play stage: always dark, whatever the theme
    property color stageIdle
    property color hudFill
    property color hudEdge
    property color onStage
    property color onStageMuted
    // The controls on the stage (`look: Theme.stageLook` on StyledButton,
    // SegmentedControl and Tag): this theme's own, or the Orbis dark set's
    // on Light, so they read on the dark stage.
    readonly property var stageLook: light ? Tokens.resolve("orbit-indigo") : theme
    // The Orbit scene's palette for the still on the launch stage: a theme's
    // own where it has one, else grey under the graphite looks, indigo elsewhere.
    readonly property var stagePalette: Orbit.PALETTES[name]
        || Orbit.PALETTES[name === "dark" || name === "orbit-graphite" ? "graphite" : "indigo"]
    // Remote Play's launch view: the still of the scene under a scrim, dark
    // under the words on the left, the scene showing on the right; the still
    // repaints once a resize settles, not on every step.
    readonly property color stageScrimStart: withAlpha(stageIdle, 0.92)
    readonly property color stageScrimMid: withAlpha(stageIdle, 0.75)
    readonly property color stageScrimEnd: withAlpha(stageIdle, 0.15)
    // A cover under a step under way (the converter's), and a track standing by.
    readonly property color coverVeil: alpha(surfaceOverlay, 0.85)
    readonly property real standbyAlpha: 0.4
    readonly property int repaintSettle: 200
    // A QR code's tile: white in every theme, so any phone reads it.
    readonly property color qrTile: "#FFFFFF"

    // ── Text (never drawn with opacity: these are the steps)
    property color textPrimary
    property color textSecondary
    property color textTertiary
    property color textDisabled

    // ── Accent (what is active or technical) and the buttons
    property color accent
    property color accentHover
    property color accentPressed
    property color accentSubtle
    property color accentText
    property color onAccent
    property color buttonPrimaryFill
    property color buttonPrimaryHover
    property color buttonPrimaryPressed
    property color buttonPrimaryText
    property color buttonSecondaryFill
    property color buttonSecondaryText
    property color buttonSecondaryEdge
    property color buttonSubtleText
    property color buttonDangerText
    property color buttonDangerEdge
    property color buttonDangerSolidFill
    property color buttonDangerSolidText

    // ── Focus, selection, hover, pressed
    property color focusRing
    property color selectionFill
    property color selectionEdge
    property color selectionText
    property color hoverFill
    property color pressedFill

    // ── States: the tone (icons, dots), its text and its fill
    property color ok
    property color okText
    property color okFill
    property color warn
    property color warnText
    property color warnFill
    property color error
    property color errorText
    property color errorFill
    property color info
    property color infoText
    property color infoFill
    // A console with a jailbreak: only its icon is tinted; the tag is neutral.
    property color henIcon
    // Set when the person chose their own jailbreak colour.
    property bool henCustom: false

    // ── Tags, strokes, tracks
    property color tagFill
    property color tagText
    property color strokeSubtle
    property color strokeControl
    property color divider
    property color strokeHighlight
    property color sheen
    property color trackFill
    property color progressFill
    // The disc a cover shows with no picture (DiscPlaceholder): a tint for
    // each kind (cd, dvd, bd), the glass it lies under, its shadow, light and
    // hub. The face and the hole are the theme's raised and sunken surfaces.
    property var artPalette: ({})

    // ── Elevation: { y, blur, color } (shadowFor draws them)
    property var elevation1: ({ y: 0, blur: 0, color: "transparent" })
    property var elevation2: ({ y: 0, blur: 0, color: "transparent" })
    property var elevation3: ({ y: 0, blur: 0, color: "transparent" })
    property var glowInUse: ({ y: 0, blur: 0, color: "transparent" })

    // The picture of the glow under the card in use ("" is the theme's shade's own).
    property string glowPicture: ""

    // ── What makes a theme a look of its own
    // How much of a control's height its corners take: 0.5 is a pill, 0 is
    // square. Everything asks corner(size): only the logo, a disc, the controller's
    // drawing, a spinner and a progress ring are round in every theme.
    property real cornerShare: 0.5
    function corner(height) { return height * cornerShare }
    // The corner of a line drawn `gap` outside another: square around what is square.
    function around(radius, gap) { return radius > 0 ? radius + gap : 0 }
    property real strokeWidth: 1
    // The names of groups in the accent (Eyebrow).
    property bool accentLabels: false
    readonly property color groupLabelText: accentLabels ? accentText : textSecondary
    // The chosen one of a few small segments is filled like a primary button.
    property bool solidChoice: false
    // The signs beside the pages' names (Tokens.MARKS).
    property bool marks: false
    // The light that follows the game's sound (SoundLight.qml): its strongest, and the picture of lines it lights, if not two glows.
    readonly property real soundGlow: light ? 0.5 : 0.85
    readonly property url soundLines: marks ? "qrc:/icons/hexlines.png" : ""
    readonly property color titleText: marks ? accentText : textPrimary
    function markOf(page) { return marks && Tokens.MARKS[page] ? Tokens.MARKS[page] : "" }
    // The caution bands' colour; "" for a theme without them.
    property string caution: ""
    // The scene drawn with letters (orbislink/ascii); "" for none.
    property string scene: ""

    // ── Shape: one radius per level. Controls and tags ask corner().
    property int radiusRow
    property int radiusCard
    property int radiusPane
    property int radiusDialog
    property int radiusWindow
    property int focusWidth
    property int focusGap
    // The chosen tab's underline, a selected row's leading bar.
    property int markWidth

    // ── Space: the 4 px grid
    property int space1
    property int space2
    property int space3
    property int space4
    property int space5
    property int space6
    property int space8
    property int space10
    property int space12
    property int pagePadding
    property int groupGap
    property int dialogPadding
    // One card padding everywhere, one row padding, one gap between cards.
    property int cardPadding
    property int rowPadding
    property int cardGap

    // ── Sizes: one control height per size
    property int controlHeightLarge   // 44: the empty state's action, Play on the stage and on the card in use
    property int controlHeight        // 36: page header, dialog footer, toolbar, fields
    property int chipHeight           // 28: everything inside a card or a list row
    property int tagHeight            // 24
    property int rowHeight
    property int rowHeightTwoLine
    property int navItemHeight
    property int menuRowHeight
    property int sideNavWidth
    property int sideNavCompact
    property int toolbarHeight
    // 40: the console chip and the services group, a step inside the toolbar band.
    readonly property int toolbarGroupHeight: toolbarHeight - 2 * space2
    property int statusHeight
    property int inspectorWidth
    property int inspectorCompact     // 320: the transfers pane in a window under compactWindow
    property int paneGap
    property int compactWindow        // 1140: under it the sidebar folds and the transfers pane narrows
    property int dockMinWindow        // 1440: under it the open transfers fold the sidebar, and start closed
    property int pageNarrow           // 600: a page under it (beside the transfers pane in a small window)…
    property int pageShortHeight      // 760: …is at least this tall, and scrolls as a whole
    property int chipRoom             // 360: a full console chip, kept before the services show their names
    property int chipFoldWidth        // 300: under it the chip shows its kind, name and icon only
    property int dialogSmall
    property int dialogMedium
    property int dialogLarge
    property int dialogXL
    property int dialogMaxHeight      // 672: a tall dialog (lists) in a big window
    property int dialogListMaxHeight  // 336: a list in a dialog's body before it scrolls
    property int footerStatusMin      // 144: a dialog footer's status line beside the buttons
    property int pageTitleMin         // 240: a page title before its actions move down
    property int bannerTextMin        // 192: a banner's sentence before its action moves down
    property int listRowWidth         // 384: a list row's own width
    property int stateViewWidth       // 480: an empty or error state's column
    property int fieldNameWidth       // 160: a name field beside the address field
    property int hoverLift            // 2: how far a clickable card rises under the mouse (Motion Full)
    property int qrSize               // 123: a QR code at a whole 3x of its 41 px, so it stays crisp
    property int tipShotMin           // 120: under this height a tip's screenshot is left out
    property int tipShotReserve       // 560: the room a tip dialog keeps for everything but its screenshot
    // Settings: the sheet's height, its sections' column, a row's control
    // (a field or a list; a list whose choices are long; a number).
    property int settingsSheetHeight  // 728
    property int settingsNavWidth     // 244
    property int settingsFieldWidth   // 240
    property int settingsWideFieldWidth // 280
    property int settingsNumberWidth  // 120
    // A theme's preview in Settings: its height, the picture's decoded
    // width, and its panes' opacity over the backdrop.
    property int previewHeight        // 84
    property int sceneLetter          // 9: a letter's height in the scene drawn with letters
    property int previewSourceWidth   // 400
    property real previewPaneOpacity  // 0.9
    // The ring around a colour swatch that sits over another.
    property int swatchRing           // 2
    // What is off (a row, a control): its opacity.
    property real disabledOpacity
    // A toned edge (a banner's, a file's on the console): the tone at this alpha.
    property real toneEdgeAlpha
    // The low point of a pulse.
    property real pulseDimOpacity

    // ── Icons: one size per context, one stroke
    property int iconInline           // 14: in text and chips
    property int iconControl          // 16: in 36 and 44 buttons, fields
    property int iconNav              // 18
    property int iconEmpty            // 24
    property int iconHero             // 40
    property real iconStroke: 1.75

    // ── Game pictures: the same sizes on every page
    // A tile's 16:9 picture is this wide (the tile adds its padding, space2,
    // on each side); the converter's cards and the skeletons are the same.
    readonly property int gameTile: 174
    // Between two tiles of the grid, across and down.
    readonly property int gameTileGap: 8
    // Under the picture: the name (20), the caption line (16) and the mono
    // line (16), space1 apart.
    readonly property int gameTileNames: 60
    // A place on the library's home: a card of the row, at least this wide.
    readonly property int placeCard: 280
    readonly property int placeCardHeight: 80
    readonly property int gameIcon: 44
    // The picture at the head of a game's details.
    readonly property int gameArt: 56
    // A PS1/PS2 box, upright, in the converter's dialog.
    readonly property int gameCover: 128
    // The names' column of a ledger of facts.
    readonly property int factLabelWidth: 112
    // The games page's inspector, inside the page from this page width.
    readonly property int gamesInspector: 330
    readonly property int gamesInspectorFrom: 900

    // ── Type (bundled fonts only). Use as `font: Theme.typeBody`; change
    // only font.weight or the family to fontMono after it, never the size.
    property string fontSans: "Figtree"
    // The display roles: Figtree Bold for now; a display face would be this
    // one line and the font file.
    property string fontDisplay: "Figtree"
    property string fontMono: "JetBrains Mono"
    property string fontMarks: "Shippori Mincho B1 ExtraBold" // SignText.qml only
    property var typeSet: Tokens.TOKENS.type
    property bool lowWindow: false // Main.qml says it
    readonly property font typeHero: fontOf("typeHero")
    readonly property font typeTitle: fontOf("typeTitle")
    readonly property font typeConsoleKind: fontOf("typeConsoleKind")
    readonly property font typeHeading: fontOf("typeHeading")
    readonly property font typeDialogTitle: fontOf("typeDialogTitle") // and an empty page's
    readonly property font typeCardTitle: fontOf("typeCardTitle")
    readonly property font typeBodyStrong: fontOf("typeBodyStrong")
    readonly property font typeLabel: fontOf("typeLabel")
    readonly property font typeBody: fontOf("typeBody")
    readonly property font typeCaption: fontOf("typeCaption")
    // The label of a 28 px chip button.
    readonly property font typeChip: fontOf("typeChip")
    // The same for a name somebody gave: never in a theme's capitals.
    readonly property font typeLabelAsIs: fontOf("typeLabel", true)
    readonly property font typeChipAsIs: fontOf("typeChip", true)
    readonly property font typeGroupLabelAsIs: fontOf("typeGroupLabel", true)
    readonly property font typeMono: fontOf("typeMono")
    readonly property font typeMonoSmall: fontOf("typeMonoSmall")
    readonly property font typeGroupLabel: fontOf("typeGroupLabel")
    // Line heights for paragraphs (lineHeightMode: Text.FixedHeight), so
    // baselines sit on the grid.
    readonly property int lineBody: typeSet.typeBody.line
    readonly property int lineCaption: lowWindow ? Math.min(typeSet.typeCaption.line, 16) : typeSet.typeCaption.line
    readonly property int lineHeading: typeSet.typeHeading.line
    readonly property int lineDialogTitle: typeSet.typeDialogTitle.line

    function fontOf(role, asIs) {
        var t = typeSet[role]
        return Qt.font({
            family: t.family === "display" ? fontDisplay : t.family === "mono" ? fontMono : fontSans,
            weight: t.weight,
            // A theme's larger titles and notes are for windows with the height for them.
            pixelSize: !lowWindow ? t.size : t.family === "display" ? Math.min(t.size, Tokens.TOKENS.type[role].size)
                     : role === "typeCaption" ? Math.min(t.size, 13) : t.size, // 13: what goes into a line of 16
            letterSpacing: t.spacing || 0,
            capitalization: t.capitals && !asIs ? Font.AllUppercase : Font.MixedCase
        })
    }

    // ── Motion: components read only these. Reduced keeps short fades and
    // drops movement; Off draws the end state at once.
    readonly property int fast: motion === "off" ? 0 : Tokens.TOKENS.motion.fast
    readonly property int normal: motion === "off" ? 0 : motion === "reduced" ? Tokens.TOKENS.motion.fast
                                                                               : Tokens.TOKENS.motion.normal
    readonly property int slow: motion === "off" ? 0 : motion === "reduced" ? Tokens.TOKENS.motion.fast
                                                                             : Tokens.TOKENS.motion.slow
    readonly property real pressScale: motion === "full" ? Tokens.TOKENS.motion.pressScale : 1
    readonly property real dialogScaleFrom: motion === "full" ? 0.98 : 1
    // Loops (pulses, skeleton sweeps, the logo's breath) only under Full;
    // a spinner turns unless Off.
    readonly property bool loops: motion === "full"
    readonly property bool spinnerTurns: motion !== "off"
    // One beat of a pulse (three at most, then still), one skeleton sweep,
    // one turn of a spinner: the same rhythm everywhere.
    readonly property int pulseBeat: Tokens.TOKENS.motion.pulseBeat
    readonly property int pulseBeatsMax: Tokens.TOKENS.motion.pulseBeatsMax
    readonly property int skeletonSweep: Tokens.TOKENS.motion.skeletonSweep
    readonly property int spinnerTurn: Tokens.TOKENS.motion.spinnerTurn
    // A loading state shows only after this, so a quick read does not flash.
    readonly property int stateDelay: Tokens.TOKENS.motion.stateDelay
    // An armed confirm (Forget) goes back to rest after this.
    readonly property int confirmTimeout: Tokens.TOKENS.motion.confirmTimeout
    // easing.type: Easing.BezierSpline; easing.bezierCurve: Theme.ease
    readonly property var ease: Tokens.TOKENS.motion.ease.concat([1, 1])
    property int tooltipDelay: 500

    // ── Helpers
    // The same colour at another opacity.
    function alpha(c, a) {
        return Qt.rgba(c.r, c.g, c.b, a)
    }
    function withAlpha(c, a) { return Qt.rgba(c.r, c.g, c.b, a) }
    // Between two colours: 0 is a, 1 is b. The alpha is a's.
    function mix(a, b, t) {
        a = Qt.color(a)
        b = Qt.color(b)
        return Qt.rgba(a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t, a.a)
    }
    // A translucent colour laid over an opaque one, as it is seen.
    function over(top, bottom) {
        top = Qt.color(top)
        bottom = Qt.color(bottom)
        return Qt.rgba(bottom.r + (top.r - bottom.r) * top.a, bottom.g + (top.g - bottom.g) * top.a,
                       bottom.b + (top.b - bottom.b) * top.a, 1)
    }
    // WCAG relative luminance and contrast ratio.
    function luminance(c) {
        c = Qt.color(c)
        function channel(v) { return v <= 0.03928 ? v / 12.92 : Math.pow((v + 0.055) / 1.055, 2.4) }
        return 0.2126 * channel(c.r) + 0.7152 * channel(c.g) + 0.0722 * channel(c.b)
    }
    function contrast(a, b) {
        var x = luminance(a), y = luminance(b)
        return (Math.max(x, y) + 0.05) / (Math.min(x, y) + 0.05)
    }
    // fg moved toward `toward` in 5 % steps (20 at most) until it reaches
    // `min` against every colour in `backs`.
    function ensureContrast(fg, backs, min, toward) {
        fg = Qt.color(fg)
        if (!Array.isArray(backs))
            backs = [backs]
        function worst(c) {
            var lowest = 99
            for (var i = 0; i < backs.length; ++i)
                lowest = Math.min(lowest, contrast(c, backs[i]))
            return lowest
        }
        if (toward === undefined)
            toward = luminance(backs[0]) > 0.4 ? "#000000" : "#FFFFFF"
        var c = fg
        min += 0.02 // the colour is stored and drawn in 8 bits a channel
        for (var step = 1; step <= 20 && worst(c) < min; ++step)
            c = mix(fg, toward, 0.05 * step)
        return Qt.rgba(c.r, c.g, c.b, 1)
    }

    // The 9-slice shadow under a floating surface: "overlay" (menus,
    // tooltips, toasts), "dialog", "window", or "inUse" (the glow
    // under the console card in use). Made by scripts/make-shadows.py: the
    // picture's border is `inset` + the corner, and the picture is laid
    // `inset` outside the surface, `y` lower.
    function shadowFor(level) {
        var e = level === "dialog" ? elevation3 : level === "window" ? elevation1
              : level === "inUse" ? glowInUse : elevation2
        var file = level === "dialog" ? "e3" : level === "window" ? "e1" : level === "inUse" ? "glow" : "e2"
        var spec = { e1: [28, 30], e2: [24, 18], e3: [48, 24], glow: [28, 18] }[file]
        return {
            source: "qrc:/icons/shadow/" + (file === "glow" && glowPicture.length > 0 ? glowPicture
                                            : file + "-" + (light ? "light" : "dark")) + ".png",
            inset: spec[0],
            border: spec[0] + spec[1],
            y: e.y,
            opacity: Qt.color(e.color).a
        }
    }

    // ── A console's state: one table for the colour, the icon and the word
    // (the card, the chip, the status line). `mood` is ConsoleCard's.
    // `look`: another set of colours (stageLook on the stage); this theme's by default.
    function stateTone(mood, look) {
        var t = look || theme
        if (mood === "ready" || mood === "direct") return t.ok
        if (mood === "unregistered") return t.warn
        if (mood === "offline" || mood === "remove") return t.error
        if (mood === "standby") return t.info
        return t.textSecondary
    }
    function stateText(mood, look) {
        var t = look || theme
        if (mood === "ready" || mood === "direct") return t.okText
        if (mood === "unregistered") return t.warnText
        if (mood === "offline" || mood === "remove") return t.errorText
        if (mood === "standby") return t.infoText
        return t.textSecondary
    }
    function stateIcon(mood) {
        if (mood === "ready" || mood === "direct") return "check-circle"
        if (mood === "unregistered") return "warning"
        if (mood === "offline" || mood === "remove") return "circle-x"
        if (mood === "standby") return "info"
        if (mood === "busy") return "loader"
        return "info"
    }
    function stateWord(mood) {
        if (mood === "ready") return qsTr("Ready")
        if (mood === "direct") return qsTr("Connects directly")
        if (mood === "unregistered") return qsTr("Not registered for Remote Play")
        if (mood === "offline") return qsTr("Not responding")
        if (mood === "standby") return qsTr("In rest mode")
        if (mood === "busy") return qsTr("Checking…")
        return qsTr("Remote Play is not in this build")
    }

    // A service's state ("available", "checking", "silent", "unavailable", other).
    function stateColor(state) {
        if (state === "available") return ok
        if (state === "checking" || state === "silent") return warn
        if (state === "unavailable") return error
        return textSecondary
    }

    function taskColor(state) {
        if (state === "completed") return ok
        if (state === "error") return error
        if (state === "cancelled") return textSecondary
        if (state === "pending") return textSecondary
        return accent
    }

    // ── Applying a theme
    // The base theme, then the colours the person changed (Settings →
    // Appearance) on top. Each chosen colour moves the tokens made from it,
    // and each is nudged until it keeps its contrast. The eight keys keep
    // their meaning: accent, hen, ok, warn, error, background, panel, text
    // (and brass, from a picture's palette).
    function apply(which, custom) {
        applyBase(which)
        henCustom = false
        if (!custom)
            return
        var dark = !light
        if (custom.panel) {
            var p = Qt.color(custom.panel)
            surfaceBase = p
            surfaceContent = p
            surfaceChrome = dark ? Qt.darker(p, 1.1) : Qt.darker(p, 1.02)
            surfaceRaised = dark ? Qt.lighter(p, 1.3) : Qt.darker(p, 1.03)
            surfaceSunken = dark ? Qt.darker(p, 1.4) : Qt.darker(p, 1.06)
            surfaceOverlay = dark ? Qt.lighter(p, 1.35) : p
            surfaceDialog = dark ? Qt.lighter(p, 1.15) : p
            buttonSecondaryFill = dark ? Qt.lighter(p, 1.6) : p
        }
        if (custom.background) {
            var b = Qt.color(custom.background)
            backdropBase = b
            backdropDeep = dark ? Qt.darker(b, 1.45) : Qt.darker(b, 1.04)
            if (dark)
                stageIdle = Qt.darker(b, 1.3)
        }
        var reading = [surfaceRaised, surfaceContent, surfaceDialog, surfaceOverlay]
        if (custom.text) {
            textPrimary = custom.text
            buttonSecondaryText = custom.text
            selectionText = custom.text
            textSecondary = mix(custom.text, backdropBase, 0.30)
            textTertiary = mix(custom.text, backdropBase, 0.42)
            tagText = mix(custom.text, backdropBase, 0.12)
            buttonSubtleText = tagText
        }
        if (custom.accent) {
            var a = Qt.color(custom.accent)
            fromAccent(a)
            accentText = ensureContrast(a, reading, 4.5, textPrimary)
            if (marks) { // its lines and its buttons' words are the accent too
                if (!custom.text)
                    buttonSecondaryText = accentText
                buttonSecondaryEdge = strokeHighlight = a
                strokeControl = mix(a, surfaceBase, 0.25)
                hudEdge = withAlpha(a, 0.5)
                strokeSubtle = withAlpha(a, 0.45)
                divider = withAlpha(a, 0.24)
                trackFill = withAlpha(a, 0.2)
                tagFill = withAlpha(a, 0.14)
            }
            selectionEdge = ensureContrast(a, surfaceRaised, 3, textPrimary)
        }
        if (custom.accent || custom.panel)
            inkPrimary()
        if (custom.brass)
            selectionEdge = ensureContrast(custom.brass, surfaceRaised, 3, textPrimary)
        if (custom.hen) {
            henIcon = ensureContrast(custom.hen, over(tagFill, surfaceRaised), 3, textPrimary)
            henCustom = true
        }
        var tones = ["ok", "warn", "error"]
        for (var i = 0; i < tones.length; ++i) {
            var key = tones[i]
            if (!custom[key])
                continue
            var tone = ensureContrast(custom[key], surfaceRaised, 3, textPrimary)
            theme[key] = tone
            theme[key + "Fill"] = withAlpha(tone, light ? 0.12 : 0.16)
            theme[key + "Text"] = ensureContrast(mix(tone, textPrimary, light ? 0.2 : 0.4),
                                                 over(theme[key + "Fill"], surfaceRaised), 4.5, textPrimary)
        }
        keepContrast(!!custom.accent)
    }

    // The tokens made from the accent: its hover and pressed steps, the
    // progress fill and the primary button.
    function fromAccent(a) {
        accent = a
        accentHover = mix(a, textPrimary, 0.15)
        accentPressed = mix(a, surfaceBase, 0.15)
        accentSubtle = withAlpha(a, 0.22)
        progressFill = a
        buttonPrimaryFill = a
        buttonPrimaryHover = accentHover
        buttonPrimaryPressed = accentPressed
    }
    // Orbis ink: the dark set's and the light set's text on the primary fill.
    readonly property var inks: [Tokens.TOKENS.dark.buttonPrimaryText, Tokens.TOKENS.light.buttonPrimaryText]
    // Dark or light ink on a fill, whichever reads; and where to move the fill if neither does.
    function inkOn(fill) { return contrast(inks[0], fill) >= contrast(inks[1], fill) ? inks[0] : inks[1] }
    function inkAway(ink) { return ink === inks[0] ? "#FFFFFF" : "#000000" }
    // Text on the primary fill, its hover and pressed steps (and on the accent) at AA;
    // the selection tint follows the fill.
    function inkPrimary() {
        var ink = inkOn(buttonPrimaryFill)
        buttonPrimaryText = ink
        onAccent = inkOn(accent)
        buttonPrimaryFill = ensureContrast(buttonPrimaryFill, ink, 4.5, inkAway(ink))
        buttonPrimaryHover = ensureContrast(buttonPrimaryHover, ink, 4.5, inkAway(ink))
        buttonPrimaryPressed = ensureContrast(buttonPrimaryPressed, ink, 4.5, inkAway(ink))
        selectionFill = mix(surfaceRaised, buttonPrimaryFill, light ? 0.14 : 0.22)
    }

    // After custom colours: every pair a screen draws keeps WCAG AA on
    // whatever moved under it (the pairs of scripts/check-contrast.py). A
    // translucent pane is taken over black and over white, the two ends of
    // any backdrop. Tokens already at AA do not move.
    function keepContrast(ownAccent) {
        function pane(c, a) { return [over(withAlpha(c, a), "#000000"), over(withAlpha(c, a), "#FFFFFF")] }
        var raised = surfaceRaised
        var content = pane(surfaceContent, surfaceContentOpacity)
        var marks = [raised].concat(content)
        // The accent first: when one's own accent moves, what was made from it
        // follows (the progress fill, the primary button and the selection
        // tint read below). A theme's own primary fill is its own colour.
        var wasAccent = String(accent) // a copy: a colour read from a property follows it
        accent = ensureContrast(accent, marks, 3) // away from the card: textPrimary is not fixed yet
        if (contrast(onAccent, accent) < 4.5) {
            onAccent = inkOn(accent)
            accent = ensureContrast(accent, onAccent, 4.5, inkAway(onAccent))
        }
        if (ownAccent && !Qt.colorEqual(accent, wasAccent)) {
            fromAccent(accent)
            inkPrimary()
        }
        progressFill = ensureContrast(progressFill, marks.concat([over(surfaceSunken, raised)]), 3)
        var reading = marks.concat([surfaceSunken], pane(surfaceChrome, surfaceChromeOpacity),
                                   pane(surfaceOverlay, surfaceOverlayOpacity),
                                   pane(surfaceDialog, surfaceDialogOpacity), [over(selectionFill, raised)])
        textPrimary = ensureContrast(textPrimary, reading, 4.5)
        textSecondary = ensureContrast(textSecondary, reading, 4.5, textPrimary)
        textTertiary = ensureContrast(textTertiary, reading, 4.5, textPrimary)
        accentText = ensureContrast(accentText, reading, 4.5, textPrimary)
        textDisabled = ensureContrast(ensureContrast(textDisabled, marks, 2.5, textPrimary),
                                      over(buttonSecondaryFill, raised), 3, textPrimary)
        // A state's words on its tint and straight on a card, a well, a menu or a dialog.
        var wells = marks.concat([over(surfaceSunken, raised)], pane(surfaceOverlay, surfaceOverlayOpacity),
                                 pane(surfaceDialog, surfaceDialogOpacity))
        var tones = ["ok", "warn", "error", "info"]
        for (var i = 0; i < tones.length; ++i) {
            theme[tones[i]] = ensureContrast(theme[tones[i]], marks, 3, textPrimary)
            theme[tones[i] + "Text"] = ensureContrast(theme[tones[i] + "Text"],
                                                      wells.concat([over(theme[tones[i] + "Fill"], raised)]),
                                                      4.5, textPrimary)
        }
        selectionText = ensureContrast(selectionText, over(selectionFill, raised), 4.5, textPrimary)
        // Borders and the ring wherever a control sits, the chrome and a selected row included.
        var controls = wells.concat(pane(surfaceChrome, surfaceChromeOpacity))
        strokeControl = ensureContrast(strokeControl, controls, 3, textPrimary)
        focusRing = ensureContrast(focusRing, controls.concat([over(selectionFill, raised)]), 3, textPrimary)
        selectionEdge = ensureContrast(selectionEdge, marks, 3, textPrimary)
        henIcon = ensureContrast(henIcon, marks, 3, textPrimary)
        tagText = ensureContrast(tagText, over(tagFill, raised), 4.5, textPrimary)
        buttonSubtleText = ensureContrast(buttonSubtleText, marks, 4.5, textPrimary)
        buttonDangerText = ensureContrast(buttonDangerText, marks, 4.5, textPrimary)
        buttonSecondaryText = ensureContrast(buttonSecondaryText, over(buttonSecondaryFill, raised), 4.5)
    }

    // The colours a picture of one's own gives the theme (Settings →
    // Appearance): its overall colour tints the background and the panes,
    // its main hue becomes the accent, a second one the selection edge and
    // the jailbreak's colour. Lightness stays the theme's, so Light stays
    // light and Graphite dark whatever the picture; text keeps its own
    // colours for the contrast. `tones` is { average, primary, secondary }.
    function paletteFrom(which, tones) {
        var out = {}
        if (!tones || !tones.average)
            return out
        var day = which === "light"
        function hueOf(c) { return c.hslHue < 0 ? 0 : c.hslHue }
        function clamp(v, lo, hi) { return Math.max(lo, Math.min(hi, v)) }
        function hex(c) { return Qt.rgba(c.r, c.g, c.b, 1).toString().toUpperCase() }
        var avg = Qt.color(tones.average)
        var h = hueOf(avg)
        var s = avg.hslHue < 0 ? 0 : avg.hslSaturation
        out.background = hex(day ? Qt.hsla(h, Math.min(s, 0.30), 0.87, 1)
                                 : Qt.hsla(h, Math.min(s, 0.32), which === "glass" ? 0.10 : 0.08, 1))
        out.panel = hex(day ? Qt.hsla(h, Math.min(s, 0.45), 0.985, 1)
                            : Qt.hsla(h, Math.min(s, 0.16), 0.17, 1))
        if (tones.primary) {
            var p = Qt.color(tones.primary)
            out.accent = hex(day ? Qt.hsla(hueOf(p), clamp(p.hslSaturation, 0.40, 0.70), 0.40, 1)
                                 : Qt.hsla(hueOf(p), clamp(p.hslSaturation, 0.35, 0.65), 0.72, 1))
        }
        if (tones.secondary) {
            var q = Qt.color(tones.secondary)
            out.brass = hex(day ? Qt.hsla(hueOf(q), clamp(q.hslSaturation * 0.6, 0.20, 0.45), 0.36, 1)
                                : Qt.hsla(hueOf(q), clamp(q.hslSaturation * 0.6, 0.20, 0.45), 0.76, 1))
            out.hen = hex(day ? Qt.hsla(hueOf(q), clamp(q.hslSaturation, 0.35, 0.60), 0.40, 1)
                              : Qt.hsla(hueOf(q), clamp(q.hslSaturation, 0.35, 0.60), 0.64, 1))
        }
        return out
    }

    // Every token of the theme, from Tokens.mjs. An unknown name is "dark".
    function applyBase(which) {
        name = which in Tokens.THEMES ? which : "dark"
        var t = Tokens.resolve(name)
        for (var key in t)
            if (key in theme)
                theme[key] = t[key]
    }

    Component.onCompleted: applyBase(name)
}
