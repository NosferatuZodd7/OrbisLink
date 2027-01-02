#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""Catches a class of bug that tests cannot see.

A QtQuick.Controls.Basic Dialog, Popup, Menu or ToolTip without its own "background"
is drawn WHITE. Since the rest of the application is dark, the text on top
takes the theme's light colours — and the result is a white window with
invisible text.

Tests do not catch it: the QML loads, there is no error at all, and the
window opens. It is caught by reading the file, which is what this does.

It also refuses Theme.onStage inside a dialog: that colour is white on
purpose, for writing over the video, and has no business on a glass
surface.

And it guards the design tokens (docs/design/DESIGN_SYSTEM_PC.md): every
file under qml/ is counted for the literals and old names the tokens
replace (rules A-J below), against scripts/design-allowlist.txt
("file rule count  # reason"). A count may only go down: above the listed
one fails, below it fails too until the list is lowered (--tighten writes
the lower counts, never higher ones), and a file not listed must be at 0.
"""
import pathlib
import re
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
KINDS = ("Dialog", "Popup", "Menu", "ToolTip")


def blocks(text, kind):
    """Returns (line, body) for each balanced `Kind {` … `}` block."""
    for m in re.finditer(r"(?<![A-Za-z_.])" + kind + r"\s*\{", text):
        # An "Overlay.modal: Rectangle" or a "property var x: Dialog"
        # does not open one of these blocks; the regex above already excludes them by the dot.
        start = m.end() - 1
        level = 0
        for i in range(start, len(text)):
            if text[i] == "{":
                level += 1
            elif text[i] == "}":
                level -= 1
                if level == 0:
                    yield text[: m.start()].count("\n") + 1, text[start : i + 1]
                    break


def no_nesting(body):
    """The body without the Dialog/Popup/Menu blocks inside it.

    Without this, a dialog without a background would pass because a child
    has one — which is exactly the case worth catching.
    """
    for kind in KINDS:
        for _, inner in list(blocks(body[1:], kind)):
            body = body.replace(inner, "")
    return body


# ── The design guard

ALLOWLIST = ROOT / "scripts/design-allowlist.txt"
RULES = {
    "A": "colour literal (hex, Qt.rgba/hsla/hsva/darker/lighter/tint)",
    "B": "type literal (pixelSize/pointSize number, font.family string, AllUppercase, letterSpacing number)",
    "C": "radius number other than 0",
    "D": "spacing, margin or padding off the 4 px grid",
    "E": "motion literal (duration number, an endless loop not gated by Theme.loops/spinnerTurns)",
    "F": "opacity below 1 on a Text or Label",
    "G": "ToolTip.visible without ToolTip.delay in the same item",
    "H": "Theme.light/glass/orbit/name outside the theme files",
    "I": "an old Theme name from the alias block",
    "J": "a third-party product name",
    "K": "a control height as a number (24/28/36/40/44/56): Theme.controlHeight, chipHeight, tagHeight, rowHeight…",
}
# Rule H: the files that may branch on the theme's name.
THEME_FILES = {"Theme.qml", "GlassBackground.qml", "OrbitBackground.qml", "Main.qml",
               "ThemeSwitcher.qml", "SettingsDialog.qml"}
NAMES = re.compile(r"macOS|Fluent|Liquid Glass|SF Symbols|SF Pro|Segoe|Windows 11")


def masked(text):
    """(no_comments, code): comments blanked; and strings blanked as well.

    Positions and newlines are kept, so a match in either maps to the same
    line and both can be brace-matched or searched.
    """
    nc, code = list(text), list(text)
    i, n = 0, len(text)
    while i < n:
        c = text[i]
        if text.startswith("//", i) or text.startswith("/*", i):
            end = text.find("\n", i) if c + text[i + 1] == "//" else text.find("*/", i) + 2
            end = n if end <= 1 or end == -1 else end
            for k in range(i, end):
                if text[k] != "\n":
                    nc[k] = code[k] = " "
            i = end
        elif c in "\"'`":
            k = i + 1
            while k < n and text[k] != c and (c == "`" or text[k] != "\n"):
                k += 2 if text[k] == "\\" else 1
            for j in range(i + 1, min(k, n)):
                if text[j] != "\n":
                    code[j] = " "
            i = k + 1
        else:
            i += 1
    return "".join(nc), "".join(code)


def brace_pairs(code):
    pairs, stack = [], []
    for i, c in enumerate(code):
        if c == "{":
            stack.append(i)
        elif c == "}" and stack:
            pairs.append((stack.pop(), i))
    return pairs


def own_text(text, pairs, pos):
    """The innermost {…} around pos, without the blocks nested in it."""
    inner = [(s, e) for s, e in pairs if s < pos < e]
    if not inner:
        return text
    s, e = max(inner)
    out = list(text[s:e + 1])
    for a, b in pairs:
        if s < a and b < e and not any(s < x < a and b < y < e for x, y in pairs):
            for k in range(a - s, b - s + 1):
                if out[k] != "\n":
                    out[k] = " "
    return "".join(out)


def old_names():
    # The names of Theme's old alias block, removed in WP13: they must not come back.
    return """background backgroundDeep sidebar brass glassWindow glassPrimary glassSecondary glassSubtle
        glassStrokeTop panel panelAlt panelOpacity glassHighlight glassBorder dialogOpacity text ink textMuted
        textMutedOpacity textOnAccent accentSoft accentSoftOpacity accentFill hen henFill textOnHen glassEdge border
        cardEdge lightHairline lightHairlineStrong lightWell lightTrack rule radius radiusSmall radiusField spacing
        gutter padding fieldHeight dialogMargin dialogInner dialogHeader dialogFooter fontHero fontTitle fontHeading
        fontCardTitle fontBody fontSmall fontCaption fontEyebrow eyebrowSpacing easeOut easeSpring cardTop
        cardBottom cardActiveBottom cardHenBottom cardHenActiveBottom cardEase panelFill panelAltFill shadow
        dialogFill menuFill controlFill controlHover""".split()


def census(path, aliases):
    """{rule: count} for one file."""
    text = path.read_text(encoding="utf-8")
    nc, code = masked(text)
    pairs = brace_pairs(code)
    count = dict.fromkeys(RULES, 0)

    def n(rule, pattern, where=nc, keep=lambda m: True):
        count[rule] += sum(1 for m in re.finditer(pattern, where) if keep(m))

    n("A", r"[\"']#[0-9A-Fa-f]{3,8}[\"']")
    n("A", r"\bQt\.(?:rgba|hsla|hsva|darker|lighter|tint)\s*\(")
    n("B", r"\b(?:pixelSize|pointSize)\s*:\s*\d")
    n("B", r"\bfont\.family\s*:\s*[\"']")
    n("B", r"\bFont\.AllUppercase\b")
    n("B", r"\bletterSpacing\s*:\s*-?\d")
    n("C", r"\bradius\s*:\s*(\d+(?:\.\d+)?)\b", keep=lambda m: float(m.group(1)) != 0)
    n("D", r"(?m)\b(?!letterSpacing|wordSpacing)\w*(?:[sS]pacing|[mM]argins?|[pP]adding)\s*:\s*(-?\d+(?:\.\d+)?)\s*(?=$|[;}/,)])",
      keep=lambda m: not (float(m.group(1)) in (0, 1, 2) or float(m.group(1)) % 4 == 0), where=nc.replace("\r", ""))
    n("E", r"\bduration\s*:\s*\d")
    n("E", r"\bloops\s*:\s*Animation\.Infinite",
      keep=lambda m: not re.search(r"Theme\.(?:loops|spinnerTurns)", own_text(code, pairs, m.start())))
    for m in re.finditer(r"(?<![\w.])(?:Text|Label)\s*\{", code):
        body = own_text(code, pairs, m.end())
        # Any value below 1 in the binding: "opacity: 0.6", "Text { opacity: 0.6 }", "a ? 0.7 : 0.6".
        count["F"] += len(re.findall(r"(?<![\w.])opacity\s*:[^\n;}]*?(?<![\w.])0?\.\d*[1-9]", body))
    n("G", r"\bToolTip\.visible\s*:", where=code,
      keep=lambda m: "ToolTip.delay" not in own_text(code, pairs, m.start()))
    if path.name not in THEME_FILES:
        n("H", r"\bTheme\.(?:light|glass|orbit|name)\b", where=code)
    if path.name != "Theme.qml" and aliases:
        n("I", r"\bTheme\.(?:" + "|".join(aliases) + r")\b", where=code)
    n("J", NAMES, where=nc)
    n("K", r"(?m)\b(?:implicitHeight|height|Layout\.(?:preferred|minimum|maximum)Height)\s*:\s*(?:24|28|36|40|44|56)\s*(?=$|[;}])",
      where=nc.replace("\r", ""))
    return {k: v for k, v in count.items() if v}


def read_allowlist():
    allowed, reasons = {}, {}
    for line in ALLOWLIST.read_text(encoding="utf-8").splitlines() if ALLOWLIST.exists() else []:
        body, _, reason = line.partition("#")
        parts = body.split()
        if len(parts) == 3:
            allowed[(parts[0], parts[1])] = int(parts[2])
            reasons[(parts[0], parts[1])] = reason.strip()
    return allowed, reasons


def guard(tighten=False):
    aliases = old_names()
    files = sorted(p for p in (ROOT / "qml").rglob("*") if p.suffix in (".qml", ".js", ".mjs"))
    found = {}
    for path in files:
        for rule, c in census(path, aliases).items():
            found[(path.relative_to(ROOT).as_posix(), rule)] = c
    for ts in sorted((ROOT / "translations").glob("*.ts")):
        c = len(NAMES.findall(ts.read_text(encoding="utf-8")))
        if c:
            found[(ts.relative_to(ROOT).as_posix(), "J")] = c
    allowed, reasons = read_allowlist()
    problems, lower = [], {}
    for key in sorted(set(found) | set(allowed)):
        now, may = found.get(key, 0), allowed.get(key, 0)
        if now > may:
            problems.append(f"{key[0]}: rule {key[1]} ({RULES[key[1]]}) counts {now}, "
                            f"the allow-list {may}: " + ("leave the name out (inspiration only)" if key[1] == "J"
                                                         else "use the tokens (Theme.*) instead"))
        elif now < may:
            lower[key] = now
    if tighten and lower:
        lines = [f"{f} {r} {found[(f, r)] if (f, r) not in lower else lower[(f, r)]}"
                 + (f"  # {reasons[(f, r)]}" if reasons.get((f, r)) else "")
                 for f, r in sorted(allowed) if lower.get((f, r), allowed[(f, r)])]
        header = [l for l in ALLOWLIST.read_text(encoding="utf-8").splitlines() if l.startswith("#")]
        ALLOWLIST.write_text("\n".join(header + lines) + "\n", encoding="utf-8")
        print(f"design-allowlist.txt: {len(lower)} count(s) lowered.")
    elif lower:
        for (f, r), now in sorted(lower.items()):
            problems.append(f"{f}: rule {r} is down to {now} from {allowed[(f, r)]}: lower it in "
                            f"scripts/design-allowlist.txt (check-qml.py --tighten)")
    return problems, found


def main():
    if "--census" in sys.argv:
        _, found = guard()
        for (f, r), c in sorted(found.items()):
            print(f"{f} {r} {c}")
        return 0
    problems, found = guard("--tighten" in sys.argv)
    for file in sorted((ROOT / "qml").rglob("*.qml")):
        text = file.read_text(encoding="utf-8")
        code = masked(text)[1]
        pairs = brace_pairs(code)
        for match in re.finditer(r"(?<![\w.])Text\s*\{", code):
            if not re.search(r"(?<![\w.])textFormat\s*:\s*Text\.PlainText\b", own_text(code, pairs, match.end())):
                line = code.count("\n", 0, match.start()) + 1
                problems.append(
                    f"{file.relative_to(ROOT)}:{line} (Text) does not say textFormat: Text.PlainText — "
                    f"without it a name from outside is drawn as HTML, and may load a picture from the network"
                )
        # A theme may have a typeface of its own: a text that sets only its size is left in the style's.
        for match in re.finditer(r"(?<![\w.])Text(?:Edit|Input|Area|Field)?\s*\{", code):
            own = own_text(code, pairs, match.end())
            if re.search(r"(?<![\w.])font\.pixelSize\s*:", own) and not re.search(r"(?<![\w.])font(?:\.family)?\s*:", own):
                line = code.count("\n", 0, match.start()) + 1
                problems.append(f"{file.relative_to(ROOT)}:{line} sets font.pixelSize and no font or font.family")
        # Merging two branches that added the same line leaves it twice, and the file no longer loads.
        for start, end in pairs:
            own = own_text(code, pairs, start + 1)[1:-1]
            names = re.findall(r"^[ \t]*([a-z][\w.]*)[ \t]*:(?!:)", own, re.M)
            for name in sorted({n for n in names if names.count(n) > 1 and n not in ("case", "default")}):
                line = code.count("\n", 0, start) + 1
                problems.append(f"{file.relative_to(ROOT)}:{line} says {name}: more than once in the same block")
        for kind in KINDS:
            for line, body in blocks(text, kind):
                own = no_nesting(body)
                name = f"{file.relative_to(ROOT)}:{line} ({kind})"
                if not re.search(r"^\s*background\s*:", own, re.M):
                    problems.append(
                        f"{name} does not define a background — "
                        f"the Basic style paints it white and the theme's text disappears"
                    )
                if "Theme.onStage" in own:
                    problems.append(
                        f"{name} uses Theme.onStage, which is white and meant for "
                        f"writing over the video, not inside a dialog"
                    )

    # The credits name the exact versions OrbisLink uses: they must follow the
    # chiaki-ng submodule and the GarlicTransfer helper pin.
    about = (ROOT / "qml/orbislink/AboutPage.qml").read_text(encoding="utf-8")
    pins = []
    helper = re.search(r'kHelperCommit = "([0-9a-f]{40})"',
                       (ROOT / "src/orbislink/saves/garlic_helper.h").read_text(encoding="utf-8"))
    if helper:
        pins.append(("GarlicTransfer (saves/garlic_helper.h)", helper.group(1)))
    try:
        # The commit checked out in the submodule (what is built), else the one recorded.
        # Not checked out, its folder is empty and git would answer with this repository's own HEAD.
        submodule = ROOT / "third-party/chiaki-ng"
        checked_out = subprocess.run(["git", "-C", str(submodule), "rev-parse", "HEAD"],
                                     capture_output=True, text=True) if (submodule / ".git").exists() else None
        commit = checked_out.stdout.strip() if checked_out and checked_out.returncode == 0 else ""
        if not re.fullmatch(r"[0-9a-f]{40}", commit):
            tree = subprocess.run(["git", "-C", str(ROOT), "ls-tree", "HEAD", "third-party/chiaki-ng"],
                                  capture_output=True, text=True, check=True).stdout.split()
            commit = tree[2] if len(tree) >= 3 else ""
        if commit:
            pins.append(("chiaki-ng (submodule)", commit))
    except (OSError, subprocess.CalledProcessError):
        pass  # not a git checkout: nothing to compare with
    for what, commit in pins:
        if commit not in about:
            problems.append(f"AboutPage.qml credits do not name {what} at {commit[:7]}: update its version and link")

    if problems:
        print("QML: problems found:\n", file=sys.stderr)
        for p in problems:
            print(f"  {p}", file=sys.stderr)
        return 1

    print("QML: every dialog, popup and menu has its own background.")
    total = {}
    for (_, r), c in found.items():
        total[r] = total.get(r, 0) + c
    print("Design guard: within scripts/design-allowlist.txt ("
          + ", ".join(f"{r} {total[r]}" for r in sorted(total)) + ").")
    return 0


if __name__ == "__main__":
    sys.exit(main())
