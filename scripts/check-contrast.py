#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""WCAG 2.2 AA for the design tokens of the five themes (ctest design_contrast).

Reads qml/orbislink/Tokens.mjs (the TOKENS literal is strict JSON), resolves
the five saved theme names the way resolve() does, and checks every pair a
screen draws: text on each surface (4.5), state colours, strokes and the
focus ring on cards and panes (3), the progress fill on its tracks (3), the labels of every button on its fill,
tags, the state texts on their tints and on every surface, the selected
row's text, field borders and the focus ring on wells, menus, dialogs and the
chrome, and the stage's HUD. Placeholders are textTertiary, checked as text.

The translucent levels (chrome, content, overlay, dialog) are checked over
any backdrop: a pane at opacity a over a backdrop pixel is, channel by
channel, between the pane over black and the pane over white, so the text
must clear both ends (and not fall between them). That covers the Orbit
scene, the room, the paper and a picture of one's own alike.

With --gui <orbislink-gui> it also runs Theme.apply() itself (the app's
--dump-theme) with hostile custom colours (Settings → Appearance) in all
five themes: the nudged tokens must pass the same pairs, and one's own
accent stays the primary button's colour.

Prints one line per failing pair (theme, pair, ratio, minimum); exit 1.
"""
import json
import pathlib
import re
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
THEMES = ["dark", "glass", "light", "orbit-indigo", "orbit-graphite"]
BACKDROPS = {"dark": "graphite-still", "glass": "room", "light": "paper",
             "orbit-indigo": "orbit-indigo", "orbit-graphite": "orbit-graphite"}

# Custom colours a person could pick: each must come out readable.
PRESETS = {
    "white text on a white panel": {"text": "#FFFFFF", "panel": "#FFFFFF"},
    "black accent": {"accent": "#000000"},
    "yellow warning": {"warn": "#FFFF00"},
    "red background": {"background": "#FF0000"},
    "all eight keys": {"accent": "#E0A030", "hen": "#C080FF", "ok": "#30C080", "warn": "#E0B040",
                       "error": "#E05050", "background": "#202830", "panel": "#283038", "text": "#E8E8E8"},
}


def tokens_mjs():
    text = (ROOT / "qml/orbislink/Tokens.mjs").read_text(encoding="utf-8")
    literal = re.search(r"export const TOKENS = (\{.*?\n\});", text, re.S).group(1)
    return json.loads(literal)


def resolve(tokens, name):
    """Tokens.mjs resolve(), in Python."""
    which = name if name in BACKDROPS else "dark"
    t = dict(tokens["shared"])
    t.update(tokens["light"] if which == "light" else tokens["dark"])
    if which in ("dark", "orbit-graphite"):
        t.update(tokens["graphite"])
    if which == "glass":
        t.update(tokens["glass"])
    return t


def rgba(c):
    """'#RRGGBB' or '#AARRGGBB' → (r, g, b, a), 0..1."""
    h = c.lstrip("#")
    a = 1.0
    if len(h) == 8:
        a, h = int(h[:2], 16) / 255, h[2:]
    return int(h[0:2], 16) / 255, int(h[2:4], 16) / 255, int(h[4:6], 16) / 255, a


def over(top, bottom, alpha=None):
    """top (at its own alpha, or `alpha`) laid on an opaque bottom."""
    t, b = rgba(top) if isinstance(top, str) else top, rgba(bottom) if isinstance(bottom, str) else bottom
    a = t[3] if alpha is None else alpha
    return tuple(b[i] + (t[i] - b[i]) * a for i in range(3)) + (1.0,)


def luminance(c):
    c = rgba(c) if isinstance(c, str) else c
    ch = [v / 12.92 if v <= 0.03928 else ((v + 0.055) / 1.055) ** 2.4 for v in c[:3]]
    return 0.2126 * ch[0] + 0.7152 * ch[1] + 0.0722 * ch[2]


def ratio(fg, bg):
    """The lowest contrast of fg over bg; bg may be a (darkest, lightest) range."""
    lf = luminance(over(fg, bg[0] if isinstance(bg, list) else bg))
    if not isinstance(bg, list):
        lb = luminance(bg)
        return (max(lf, lb) + 0.05) / (min(lf, lb) + 0.05)
    lo, hi = sorted(luminance(b) for b in bg)
    if lo <= lf <= hi:
        return 1.0
    lb = lo if abs(lf - lo) < abs(lf - hi) else hi
    return (max(lf, lb) + 0.05) / (min(lf, lb) + 0.05)


def pairs(t):
    """(label, fg, background, minimum) for one resolved theme."""
    def pane(key):  # a translucent level over any backdrop pixel: [over black, over white]
        a = t.get(key + "Opacity", 1)
        return [over(t[key], "#000000", a), over(t[key], "#FFFFFF", a)]

    raised = rgba(t["surfaceRaised"])
    surfaces = {"raised": raised, "sunken": over(t["surfaceSunken"], raised),
                "content": pane("surfaceContent"), "chrome": pane("surfaceChrome"),
                "overlay": pane("surfaceOverlay"), "dialog": pane("surfaceDialog"),
                "selection": over(t["selectionFill"], raised)}
    out = []
    for fg in ("textPrimary", "textSecondary", "textTertiary", "accentText"):
        for name, bg in surfaces.items():
            out.append((f"{fg} on {name}", t[fg], bg, 4.5))
    for name in ("raised", "content"):
        out.append((f"textDisabled on {name}", t["textDisabled"], surfaces[name], 2.5))
    out.append(("textDisabled on buttonSecondaryFill", t["textDisabled"], over(t["buttonSecondaryFill"], raised), 3))
    for tone in ("ok", "warn", "error", "info"):
        out.append((f"{tone}Text on {tone}Fill", t[tone + "Text"], over(t[tone + "Fill"], raised), 4.5))
        # The state's words drawn straight on a card, a pane or a dialog (an error line, a status).
        for name in ("raised", "sunken", "content", "overlay", "dialog"):
            out.append((f"{tone}Text on {name}", t[tone + "Text"], surfaces[name], 4.5))
    out.append(("selectionText on selection", t["selectionText"], surfaces["selection"], 4.5))
    out.append(("textPrimary on accentSubtle", t["textPrimary"], over(t["accentSubtle"], raised), 4.5))
    for fg in ("ok", "warn", "error", "info", "accent", "strokeControl", "focusRing", "selectionEdge", "henIcon"):
        for name in ("raised", "content"):
            out.append((f"{fg} on {name}", t[fg], surfaces[name], 3))
    # A field's border and the focus ring wherever a control sits: wells, menus, dialogs, the chrome, a selected row.
    for fg in ("strokeControl", "focusRing"):
        for name in ("sunken", "overlay", "dialog", "chrome"):
            out.append((f"{fg} on {name}", t[fg], surfaces[name], 3))
    out.append(("focusRing on selection", t["focusRing"], surfaces["selection"], 3))
    for name in ("raised", "sunken", "content"):
        out.append((f"progressFill on {name}", t["progressFill"], surfaces[name], 3))
    for fill in ("buttonPrimaryFill", "buttonPrimaryHover", "buttonPrimaryPressed"):
        out.append((f"buttonPrimaryText on {fill}", t["buttonPrimaryText"], over(t[fill], raised), 4.5))
    out.append(("buttonSecondaryText on buttonSecondaryFill", t["buttonSecondaryText"],
                over(t["buttonSecondaryFill"], raised), 4.5))
    for fg in ("buttonSubtleText", "buttonDangerText"):
        for name in ("raised", "content"):
            out.append((f"{fg} on {name}", t[fg], surfaces[name], 4.5))
    out.append(("buttonDangerSolidText on its fill", t["buttonDangerSolidText"], t["buttonDangerSolidFill"], 4.5))
    out.append(("onAccent on accent", t["onAccent"], t["accent"], 4.5))
    out.append(("tagText on tagFill", t["tagText"], over(t["tagFill"], raised), 4.5))
    for fg in ("onStage", "onStageMuted"):
        for name, under in (("stageIdle", t["stageIdle"]), ("white", "#FFFFFF")):
            out.append((f"{fg} on hudFill over {name}", t[fg], over(t["hudFill"], under), 4.5))
    return out


def check(label, t):
    failures = []
    for what, fg, bg, minimum in pairs(t):
        r = ratio(fg, bg)
        if r < minimum - 1e-9:
            failures.append(f"{label}: {what} is {r:.2f}, needs {minimum}")
    return failures


def main():
    args = sys.argv[1:]
    tokens = tokens_mjs()
    failures, checked = [], 0
    for name in THEMES:
        failures += check(name, resolve(tokens, name))
        checked += 1
    if "--gui" in args:
        gui = args[args.index("--gui") + 1]
        cases = [{"theme": n, "custom": c} for c in PRESETS.values() for n in THEMES]
        run = subprocess.run([gui, "--dump-theme", json.dumps(cases)], capture_output=True, text=True,
                             env={**__import__("os").environ, "QT_QPA_PLATFORM": "offscreen"}, timeout=120)
        if run.returncode != 0:
            print(f"{gui} --dump-theme failed:\n{run.stderr}", file=sys.stderr)
            return 1
        dumped = json.loads(run.stdout)
        if len(dumped) != len(cases):
            print(f"--dump-theme gave {len(dumped)} theme(s) for {len(cases)} case(s)", file=sys.stderr)
            return 1
        for case, t in zip(cases, dumped):
            preset = next(k for k, v in PRESETS.items() if v is case["custom"])
            failures += check(f"{case['theme']} + {preset}", t)
            # One's own accent is the primary button's colour too, wherever it was nudged to.
            if "accent" in case["custom"] and t["buttonPrimaryFill"].upper() != t["accent"].upper():
                failures.append(f"{case['theme']} + {preset}: buttonPrimaryFill {t['buttonPrimaryFill']}"
                                f" is not the accent {t['accent']}")
            checked += 1
    if failures:
        print("Contrast below WCAG 2.2 AA:\n", file=sys.stderr)
        for f in failures:
            print(f"  {f}", file=sys.stderr)
        return 1
    print(f"Contrast: {checked} theme(s), every pair at WCAG 2.2 AA.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
