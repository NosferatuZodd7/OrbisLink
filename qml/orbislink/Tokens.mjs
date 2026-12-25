// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The design tokens of the five themes, as data: Theme.qml reads them, and so
// can a script (scripts/check-contrast.py json.loads the TOKENS literal below,
// so it stays strict JSON: double quotes, no comments, no trailing commas).
//
// Four sets and what every theme shares. Colours are Qt's #AARRGGBB (alpha
// first) or #RRGGBB; "<name>Opacity" is the alpha a translucent pane is drawn
// at over the backdrop. The saved theme names resolve to them (resolve()):
//   dark (Graphite)  the dark set with the neutral graphite surfaces, still
//   glass            the dark set, clearer panes, over the recoloured room
//   light            the light set, over lavender paper
//   orbit-indigo     the dark set over the Orbit scene
//   orbit-graphite   the dark set with the graphite surfaces, over the scene
// Accent, primary, selection, states and focus are always the dark or light
// set's own: graphite and glass only change surfaces, strokes, text or
// opacities.
export const TOKENS = {
    "dark": {
        "backdropBase": "#06050D",
        "backdropDeep": "#2A2152",
        "surfaceBase": "#0B0919",
        "surfaceBaseOpacity": 0.9,
        "surfaceChrome": "#110E26",
        "surfaceChromeOpacity": 0.9,
        "surfaceContent": "#0B0919",
        "surfaceContentOpacity": 0.95,
        "surfaceRaised": "#17132F",
        "surfaceSunken": "#07060F",
        "surfaceOverlay": "#161233",
        "surfaceOverlayOpacity": 0.97,
        "surfaceDialog": "#120F2A",
        "surfaceDialogOpacity": 1.0,
        "scrim": "#8C03020A",
        "stageIdle": "#07060F",
        "hudFill": "#CC0B0919",
        "hudEdge": "#2EBEB9FF",
        "onStage": "#F2F4FF",
        "onStageMuted": "#B9BCE4",
        "textPrimary": "#EEF0FF",
        "textSecondary": "#B9BCE4",
        "textTertiary": "#9C9ECD",
        "textDisabled": "#6E6C98",
        "accent": "#5AD7FF",
        "accentHover": "#76DDFF",
        "accentPressed": "#4DB8DB",
        "accentSubtle": "#389C86FF",
        "accentText": "#5AD7FF",
        "onAccent": "#06050D",
        "buttonPrimaryFill": "#9C86FF",
        "buttonPrimaryHover": "#AE9CFF",
        "buttonPrimaryPressed": "#8A74EE",
        "buttonPrimaryText": "#0B0919",
        "buttonSecondaryFill": "#221C45",
        "buttonSecondaryText": "#EEF0FF",
        "buttonSecondaryEdge": "#29BEB9FF",
        "buttonSubtleText": "#DEDEF6",
        "buttonDangerText": "#FF9AA5",
        "buttonDangerEdge": "#99FF7F8D",
        "buttonDangerSolidFill": "#FF7F8D",
        "buttonDangerSolidText": "#2A0309",
        "focusRing": "#F2F4FF",
        "selectionFill": "#2A2160",
        "selectionEdge": "#B3A1FF",
        "selectionText": "#EEF0FF",
        "hoverFill": "#12FFFFFF",
        "pressedFill": "#08FFFFFF",
        "ok": "#4ADBA0",
        "okText": "#94E4CB",
        "okFill": "#294ADBA0",
        "warn": "#F5B83D",
        "warnText": "#F2D194",
        "warnFill": "#29F5B83D",
        "error": "#FF7F8D",
        "errorText": "#F7B2C0",
        "errorFill": "#29FF7F8D",
        "info": "#5AD7FF",
        "infoText": "#9DE2FF",
        "infoFill": "#295AD7FF",
        "henIcon": "#B3A1FF",
        "tagFill": "#14FFFFFF",
        "tagText": "#DEDEF6",
        "strokeSubtle": "#21BEB9FF",
        "strokeControl": "#8A86C0",
        "divider": "#24BEB9FF",
        "strokeHighlight": "#4CC4B8FF",
        "sheen": "#0F9C86FF",
        "trackFill": "#2EBEB9FF",
        "progressFill": "#5AD7FF",
        "artPalette": {
            "cd": "#CFCBE0",
            "dvd": "#BCD2DC",
            "bd": "#A7BCE2",
            "glassTop": "#13FFFFFF",
            "glassBottom": "#2E000000",
            "shadow": "#38000000",
            "faceMix": 0.12,
            "edgeAlpha": 0.45,
            "ringAlpha": 0.24,
            "glint": "#1AFFFFFF",
            "glintSoft": "#0AFFFFFF",
            "hub": "#1AFFFFFF",
            "hubEdge": "#47FFFFFF",
            "holeEdge": "#33FFFFFF",
            "labelMix": 0
        },
        "elevation1": {
            "y": 10,
            "blur": 28,
            "color": "#4C000000"
        },
        "elevation2": {
            "y": 8,
            "blur": 24,
            "color": "#70000000"
        },
        "elevation3": {
            "y": 18,
            "blur": 48,
            "color": "#94000000"
        },
        "glowInUse": {
            "y": 8,
            "blur": 28,
            "color": "#389C86FF"
        }
    },
    "light": {
        "backdropBase": "#ECE9F8",
        "backdropDeep": "#DCD6F5",
        "surfaceBase": "#FFFFFF",
        "surfaceBaseOpacity": 0.92,
        "surfaceChrome": "#F3F1FB",
        "surfaceChromeOpacity": 0.88,
        "surfaceContent": "#FFFFFF",
        "surfaceContentOpacity": 0.95,
        "surfaceRaised": "#F7F5FD",
        "surfaceSunken": "#EFECF8",
        "surfaceOverlay": "#FCFBFF",
        "surfaceOverlayOpacity": 0.97,
        "surfaceDialog": "#FFFFFF",
        "surfaceDialogOpacity": 1.0,
        "scrim": "#4C120E33",
        "stageIdle": "#07060F",
        "hudFill": "#CC0B0919",
        "hudEdge": "#2EBEB9FF",
        "onStage": "#F2F4FF",
        "onStageMuted": "#B9BCE4",
        "textPrimary": "#120E33",
        "textSecondary": "#4A4675",
        "textTertiary": "#5A5683",
        "textDisabled": "#8783A9",
        "accent": "#3D5CF0",
        "accentHover": "#3550D4",
        "accentPressed": "#2E45B8",
        "accentSubtle": "#1F5532D6",
        "accentText": "#3248C1",
        "onAccent": "#FFFFFF",
        "buttonPrimaryFill": "#5532D6",
        "buttonPrimaryHover": "#4A2BBE",
        "buttonPrimaryPressed": "#3F24A6",
        "buttonPrimaryText": "#FFFFFF",
        "buttonSecondaryFill": "#FFFFFF",
        "buttonSecondaryText": "#120E33",
        "buttonSecondaryEdge": "#29120E33",
        "buttonSubtleText": "#2E2A57",
        "buttonDangerText": "#A8243A",
        "buttonDangerEdge": "#99C42B3C",
        "buttonDangerSolidFill": "#C42B3C",
        "buttonDangerSolidText": "#FFFFFF",
        "focusRing": "#120E33",
        "selectionFill": "#E8E2FF",
        "selectionEdge": "#5532D6",
        "selectionText": "#120E33",
        "hoverFill": "#0A120E33",
        "pressedFill": "#12120E33",
        "ok": "#0E7A52",
        "okText": "#0F5F4A",
        "okFill": "#1F0E7A52",
        "warn": "#8A5A12",
        "warnText": "#6C471A",
        "warnFill": "#1F8A5A12",
        "error": "#C42B3C",
        "errorText": "#98243A",
        "errorFill": "#1FC42B3C",
        "info": "#3D5CF0",
        "infoText": "#3248C1",
        "infoFill": "#1F3D5CF0",
        "henIcon": "#5532D6",
        "tagFill": "#0F120E33",
        "tagText": "#2E2A57",
        "strokeSubtle": "#1A120E33",
        "strokeControl": "#747099",
        "divider": "#1F120E33",
        "strokeHighlight": "#F2FFFFFF",
        "sheen": "#00FFFFFF",
        "trackFill": "#1A120E33",
        "progressFill": "#3D5CF0",
        "artPalette": {
            "cd": "#77728E",
            "dvd": "#5B7581",
            "bd": "#556E98",
            "glassTop": "#B3FFFFFF",
            "glassBottom": "#99EDEBF5",
            "shadow": "#0F000000",
            "faceMix": 0.16,
            "edgeAlpha": 0.55,
            "ringAlpha": 0.3,
            "glint": "#80FFFFFF",
            "glintSoft": "#38FFFFFF",
            "hub": "#D9FFFFFF",
            "hubEdge": "#1A000000",
            "holeEdge": "#24000000",
            "labelMix": 0.3
        },
        "elevation1": {
            "y": 10,
            "blur": 28,
            "color": "#1A120E33"
        },
        "elevation2": {
            "y": 8,
            "blur": 24,
            "color": "#26120E33"
        },
        "elevation3": {
            "y": 18,
            "blur": 48,
            "color": "#33120E33"
        },
        "glowInUse": {
            "y": 8,
            "blur": 24,
            "color": "#295532D6"
        }
    },
    "graphite": {
        "backdropBase": "#0A0B0E",
        "backdropDeep": "#1A1D23",
        "surfaceBase": "#0F1115",
        "surfaceChrome": "#14161B",
        "surfaceContent": "#0F1115",
        "surfaceRaised": "#191C22",
        "surfaceSunken": "#0A0B0E",
        "surfaceOverlay": "#1D2026",
        "surfaceDialog": "#16181D",
        "scrim": "#8C000000",
        "textPrimary": "#EDEFF3",
        "textSecondary": "#B5BBC6",
        "textTertiary": "#9AA1AE",
        "textDisabled": "#737985",
        "buttonSecondaryFill": "#23272E",
        "buttonSecondaryEdge": "#29DCE2EC",
        "buttonSubtleText": "#DCE0E8",
        "selectionFill": "#262A3A",
        "selectionText": "#EDEFF3",
        "strokeSubtle": "#1FDCE2EC",
        "strokeControl": "#8A909C",
        "divider": "#1FDCE2EC",
        "strokeHighlight": "#1FFFFFFF",
        "tagFill": "#14FFFFFF",
        "tagText": "#DCE0E8",
        "trackFill": "#2EDCE2EC",
        "glowInUse": {
            "y": 8,
            "blur": 28,
            "color": "#299C86FF"
        }
    },
    "glass": {
        "surfaceChromeOpacity": 0.84,
        "surfaceContentOpacity": 0.9
    },
    "shared": {
        "focusWidth": 2,
        "focusGap": 2,
        "markWidth": 3,
        "radiusRow": 10,
        "radiusCard": 18,
        "radiusPane": 24,
        "radiusDialog": 24,
        "radiusWindow": 30,
        "space1": 4,
        "space2": 8,
        "space3": 12,
        "space4": 16,
        "space5": 20,
        "space6": 24,
        "space8": 32,
        "space10": 40,
        "space12": 48,
        "pagePadding": 32,
        "groupGap": 28,
        "dialogPadding": 24,
        "controlHeight": 36,
        "controlHeightLarge": 44,
        "chipHeight": 28,
        "tagHeight": 24,
        "rowHeight": 40,
        "rowHeightTwoLine": 56,
        "navItemHeight": 40,
        "sideNavWidth": 232,
        "sideNavCompact": 72,
        "toolbarHeight": 56,
        "statusHeight": 32,
        "inspectorWidth": 360,
        "inspectorCompact": 320,
        "paneGap": 12,
        "iconInline": 14,
        "iconControl": 16,
        "iconNav": 18,
        "iconEmpty": 24,
        "iconHero": 40,
        "iconStroke": 1.75,
        "fontSans": "Figtree",
        "fontDisplay": "Figtree",
        "fontMono": "JetBrains Mono",
        "cardPadding": 16,
        "rowPadding": 12,
        "cardGap": 16,
        "menuRowHeight": 36,
        "compactWindow": 1140,
        "dockMinWindow": 1440,
        "pageNarrow": 600,
        "pageShortHeight": 760,
        "chipRoom": 360,
        "chipFoldWidth": 300,
        "dialogSmall": 440,
        "dialogMedium": 600,
        "dialogLarge": 840,
        "dialogXL": 980,
        "dialogMaxHeight": 672,
        "dialogListMaxHeight": 336,
        "footerStatusMin": 144,
        "pageTitleMin": 240,
        "bannerTextMin": 192,
        "listRowWidth": 384,
        "stateViewWidth": 480,
        "fieldNameWidth": 160,
        "hoverLift": 2,
        "qrSize": 123,
        "tipShotMin": 120,
        "tipShotReserve": 560,
        "settingsSheetHeight": 728,
        "settingsNavWidth": 244,
        "settingsFieldWidth": 240,
        "settingsWideFieldWidth": 280,
        "settingsNumberWidth": 120,
        "previewHeight": 84,
        "previewSourceWidth": 400,
        "previewPaneOpacity": 0.9,
        "swatchRing": 2,
        "disabledOpacity": 0.5,
        "toneEdgeAlpha": 0.4,
        "pulseDimOpacity": 0.35,
        "tooltipDelay": 500
    },
    "type": {
        "typeHero": {
            "family": "display",
            "weight": 700,
            "size": 44,
            "line": 48,
            "spacing": -0.3
        },
        "typeTitle": {
            "family": "display",
            "weight": 700,
            "size": 32,
            "line": 36,
            "spacing": -0.3
        },
        "typeConsoleKind": {
            "family": "display",
            "weight": 700,
            "size": 28,
            "line": 30,
            "spacing": -0.2
        },
        "typeHeading": {
            "family": "sans",
            "weight": 700,
            "size": 20,
            "line": 26
        },
        "typeCardTitle": {
            "family": "sans",
            "weight": 700,
            "size": 17,
            "line": 22
        },
        "typeBodyStrong": {
            "family": "sans",
            "weight": 600,
            "size": 14,
            "line": 20
        },
        "typeBody": {
            "family": "sans",
            "weight": 400,
            "size": 14,
            "line": 20
        },
        "typeLabel": {
            "family": "sans",
            "weight": 600,
            "size": 14,
            "line": 20
        },
        "typeCaption": {
            "family": "sans",
            "weight": 400,
            "size": 12,
            "line": 16
        },
        "typeMono": {
            "family": "mono",
            "weight": 400,
            "size": 13,
            "line": 18
        },
        "typeGroupLabel": {
            "family": "sans",
            "weight": 700,
            "size": 13,
            "line": 18
        },
        "typeChip": {
            "family": "sans",
            "weight": 600,
            "size": 13,
            "line": 18
        },
        "typeMonoSmall": {
            "family": "mono",
            "weight": 400,
            "size": 12,
            "line": 16
        }
    },
    "motion": {
        "fast": 120,
        "normal": 200,
        "slow": 320,
        "pressScale": 0.98,
        "ease": [
            0.2,
            0,
            0,
            1
        ],
        "pulseBeat": 1200,
        "pulseBeatsMax": 3,
        "skeletonSweep": 1300,
        "spinnerTurn": 900,
        "stateDelay": 300,
        "confirmTimeout": 4000
    }
};

// What the backdrop behind the panes is, per saved theme name.
const BACKDROPS = {
    "dark": "graphite-still", "glass": "room", "light": "paper",
    "orbit-indigo": "orbit-indigo", "orbit-graphite": "orbit-graphite"
};

// Every token of one theme in a flat object (an unknown name is "dark").
export function resolve(name) {
    const which = BACKDROPS[name] ? name : "dark";
    const t = Object.assign({}, TOKENS.shared, which === "light" ? TOKENS.light : TOKENS.dark);
    if (which === "dark" || which === "orbit-graphite")
        Object.assign(t, TOKENS.graphite);
    if (which === "glass")
        Object.assign(t, TOKENS.glass);
    t.backdropKind = BACKDROPS[which];
    return t;
}
