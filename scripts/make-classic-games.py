#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""Writes src/orbislink/fpkg/classic_known_games.h from a copy of the
public-domain PS2-Configs repository (github.com/Exodius/PS2-Configs, the
Unlicense): the settings (TEXT) and scripts (LUA) that PS2 games were tested
with on the PS4's own PS2 emulator.

Left out: NOT_TESTED and the generic "Default Config" (it would break games
that need the opposite), whatever its own comment calls untested or still
unplayable, and lines that only repeat what the emulator's config already
says. Anything the script does not understand stops it.

Usage: make-classic-games.py <PS2-Configs folder>
"""

import os
import re
import sys

OUTPUT = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))),
                      "src", "orbislink", "fpkg", "classic_known_games.h")

# What config-emu-ps4.txt of both emulators says already.
SHIPPED = {"--host-osd": "0", "--host-audio": "1", "--host-display-mode": "full",
           "--ps2-lang": "system", "--gs-uprender": "2x2", "--gs-upscale": "edgesmooth"}
# The package's own lines, never a game's setting.
PACKAGE = re.compile(r"--(path-.*|image.*|rom|ps2-title-id|max-disc-num|boot-disc-id)$")
# The modules in the emulator's lua_include.
MODULES = {"ee-cpr0-alias", "utils", "MipsInsn", "pad-and-key", "ee-hwaddr", "PadStick", "sprite",
           "pad-connect-type", "ee-gpr-alias", "language"}
# Options the older emulator ("Rogue v1") does not have, from the list of
# options in each emulator's program; and one that is in neither.
JAK_ONLY = {"--ee-injection-kernel", "--ee-injection-title", "--ee-sif0-cycle-scalar", "--ee-sif1-cycle-scalar",
            "--force-frame-blend", "--gs-adaptive-frameskip", "--gs-frontend-opt-mode", "--gs-h2l-accurate-hash",
            "--gs-h2l-list-opt", "--gs-ignore-dirty-page-border", "--gs-override-small-tri-area",
            "--iop-sif1-cycle-scalar", "--safe-area-min", "--vu0-jalr-cache-policy", "--vu0-jr-cache-policy",
            "--vu0-mpg-cycles", "--vu1-jalr-cache-policy", "--vu1-jr-cache-policy"}
UNKNOWN = {"--vu1-di-bit"}
NOT_GOOD = re.compile(r"untested|unplayable", re.I)


def read(path):
    with open(path, "rb") as handle:
        return handle.read().decode("ascii").replace("\r\n", "\n")


def serial_of(name):
    match = re.fullmatch(r"([A-Z]{4})[_-](\d{3})\.?(\d{2})", name)
    return match and "%s-%s%s" % match.groups()


def settings(name, text):
    """(options, comments) of a TEXT file."""
    options, comments = {}, []
    lines = []
    for line in text.split("\n"):
        line, _, comment = line.partition("#")
        if comment.strip() and comment.strip() not in comments:
            comments.append(comment.strip())
        if not line.strip():
            continue
        match = re.fullmatch(r"(--[a-z0-9-]+) *= *(\"[^\" ]+\"|[^\" ]+)", line.strip())
        if not match or "--" in match.group(2):
            sys.exit("%s: not a setting: %s" % (name, line))
        option, value = match.groups()
        if PACKAGE.match(option) or option in UNKNOWN:
            print("%s: left out %s" % (name, line.strip()))
            continue
        if option.endswith("-range"):
            # One file forgets the second 0x: "0x14D040,14D070".
            start, end = (int(part, 16) for part in value.split(","))
            if start > end:
                sys.exit("%s: a range that ends before it starts: %s" % (name, line))
            if not value.split(",")[1].startswith("0x"):
                value = value.replace(",", ",0x")
        elif options.get(option, value) != value:
            sys.exit("%s: two values for %s" % (name, option))
        options[option] = value
        if SHIPPED.get(option) != value.lower() and option + "=" + value not in lines:
            lines.append(option + "=" + value)
    return lines, comments


def script(name, text):
    """(script, version of the emulator's Lua interface it asks for) of a LUA file."""
    # Two files end in a "#" comment, which is the config's and not Lua's:
    # the emulator would refuse the whole script.
    lines = [re.sub(r"^#", "-- ", line.rstrip()) for line in text.strip().split("\n")]
    text = "\n".join(lines) + "\n"
    version = re.search(r"^apiRequest\((\d+\.\d+)\)", text, re.M)
    if not version:
        sys.exit("%s: no apiRequest" % name)
    code = re.sub(r"--.*", "", text)
    for module in re.findall(r"\brequire\W+([\w-]+)", code):
        if module not in MODULES:
            sys.exit("%s: needs %s, which the emulator does not have" % (name, module))
    return text, float(version.group(1))


def collect(folder, parse):
    groups = {}
    for name in sorted(os.listdir(folder)):
        text = read(os.path.join(folder, name))
        if not text.strip():
            continue
        serial = serial_of(name)
        if not serial:
            sys.exit("not named after a serial: " + name)
        if NOT_GOOD.search(text):
            print("%s: left out, its own comment says it does not do" % name)
            continue
        groups.setdefault(parse(name, text), []).append(serial)
    return sorted(groups.items(), key=lambda group: group[1])


def entry(serials, jak, body):
    return "\t{\"%s\", %s,\n%s},\n" % (" ".join(serials), "true" if jak else "false", body)


def main():
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    folder = sys.argv[1]

    def parse_settings(name, text):
        lines, comments = settings(name, text)
        return tuple(lines), tuple(comments)

    out = """// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Written by scripts/make-classic-games.py; do not edit. The settings and
// scripts are those of PS2-Configs (github.com/Exodius/PS2-Configs), released
// into the public domain with the Unlicense; the notes are its authors'.
#pragma once

namespace orbislink::fpkg {

struct KnownGame
{
	const char *serials; // "SLUS-20013 SLES-50432"
	bool jakOnly;        // tested with, or written for, the newer emulator ("Jak v2")
	const char *text;    // options, one a line; or a script
};

inline constexpr KnownGame kKnownSettings[] = {
"""
    count = 0
    for (lines, comments), serials in collect(os.path.join(folder, "TEXT"), parse_settings):
        if not lines:
            print("%s: nothing left" % " ".join(serials))
            continue
        count += len(serials)
        out += "".join("\t// %s\n" % comment for comment in comments)
        jak = (any(re.search(r"\bjak\b", comment, re.I) for comment in comments)
               or any(line.split("=")[0] in JAK_ONLY for line in lines))
        out += entry(serials, jak, "\n".join('\t\t"%s\\n"' % line.replace('"', '\\"') for line in lines))
    out += "};\n\ninline constexpr KnownGame kKnownScripts[] = {\n"
    scripts = 0
    for (text, version), serials in collect(os.path.join(folder, "LUA"), script):
        scripts += len(serials)
        # Which emulator knows more than version 0.1 is only on record for Jak v2 (2.2).
        out += entry(serials, version > 0.1, 'R"lua(' + text + ')lua"')
    out += "};\n\n} // namespace orbislink::fpkg\n"
    with open(OUTPUT, "w", newline="\n") as handle:
        handle.write(out)
    print("%d serials with settings, %d with a script" % (count, scripts))


if __name__ == "__main__":
    main()
