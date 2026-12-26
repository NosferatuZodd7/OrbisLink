#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""Catches a class of bug that tests cannot see.

A QtQuick.Controls.Basic Dialog, Popup or Menu without its own "background"
is drawn WHITE. Since the rest of the application is dark, the text on top
takes the theme's light colours — and the result is a white window with
invisible text.

Tests do not catch it: the QML loads, there is no error at all, and the
window opens. It is caught by reading the file, which is what this does.

It also refuses Theme.onStage inside a dialog: that colour is white on
purpose, for writing over the video, and has no business on a glass
surface.
"""
import pathlib
import re
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
KINDS = ("Dialog", "Popup", "Menu")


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


def main():
    problems = []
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
        checked_out = subprocess.run(["git", "-C", str(ROOT / "third-party/chiaki-ng"), "rev-parse", "HEAD"],
                                     capture_output=True, text=True)
        commit = checked_out.stdout.strip() if checked_out.returncode == 0 else ""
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
    return 0


if __name__ == "__main__":
    sys.exit(main())
