#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""The game chosen in the library stays chosen when the console goes in the middle of a reading, and comes back; and the copy of a
save picked in its question is the one that goes to the console.

The window is asked what it shows (orbislink-gui --selftest-ask); the console is the fake one.
"""

from __future__ import annotations

import argparse
import base64
import json
import os
import subprocess
import sys
import tempfile
import time

from run_integration import child_env, free_port

GAMES = [f"CUSA{number:05}" for number in range(1, 6)]
# The library's page, among everything in the window.
VIEW = ("(function look(item) { if (item.chosenKey !== undefined) return item; for (var i = 0; i < item.children.length; ++i) {"
        " var found = look(item.children[i]); if (found) return found } return null })(window.contentItem)")
USER, PSID = "3a7c5e91", "3f6a2c8e41d7b095"


def first(test: str) -> str:
    """The first item shown in the window, dialogs too, for which `test` is true."""
    return ("(function look(item) { if (!item.visible) return null; if (" + test + ") return item;"
            " for (var i = 0; i < item.children.length; ++i) { var found = look(item.children[i]); if (found) return found }"
            " return null })((function top(item) { return item.parent ? top(item.parent) : item })(window.contentItem))")


def write_save(folder: str, image: str, fill: str) -> None:
    os.makedirs(folder, exist_ok=True)
    for name, size in ((image, 4096), ("SAVE1.bin", 96)):
        with open(os.path.join(folder, name), "w", encoding="ascii") as out:
            out.write(fill * size)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--gui", required=True)
    parser.add_argument("--mock", required=True)
    arguments = parser.parse_args()
    ftp, api = free_port(), free_port()

    with tempfile.TemporaryDirectory(prefix="orbislink-library-", ignore_cleanup_errors=True) as home:
        disk = os.path.join(home, "console")
        for game in GAMES:
            os.makedirs(os.path.join(disk, "user", "app", game))
            with open(os.path.join(disk, "user", "app", game, "app.pkg"), "wb") as out:
                out.write(b"\x7fCNT" + bytes(100))
        os.makedirs(os.path.join(disk, "data"))
        saves, vault = os.path.join(disk, "user", "home", USER, "savedata", GAMES[0]), os.path.join(home, "vault")
        write_save(saves, "sdimg_SAVE1", "n")
        config = os.path.join(home, "config", "orbislink")
        os.makedirs(config)
        with open(os.path.join(config, "settings.json"), "w", encoding="utf-8") as out:
            json.dump({"check_for_updates": False, "first_run_done": True, "stable_channel_defaulted": True, "language": "en",
                       "console_name": "Console", "console_address": "127.0.0.1", "http_port": free_port(), "save_vault_folder": vault,
                       "save_account_links": {USER: base64.b64encode(bytes.fromhex(PSID)[::-1]).decode()}, "consoles": [
                           {"name": "Console", "address": "127.0.0.1", "type": "ps4", "ftp_port": ftp, "installer_port": api}]}, out)

        def turn_on(*flags: str) -> subprocess.Popen:
            mock = subprocess.Popen([sys.executable, arguments.mock, "--print-ports", "--ftp-port", str(ftp), "--api-port", str(api),
                                     "--root", disk, *flags], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True, env=child_env())
            mock.stdout.readline()
            return mock

        def turn_off(mock: subprocess.Popen) -> None:
            mock.kill()
            mock.wait()

        environment = child_env() | {"QT_QPA_PLATFORM": "offscreen", "HOME": home, "XDG_CONFIG_HOME": os.path.join(home, "config"),
                                     "XDG_CACHE_HOME": os.path.join(home, "cache")}
        console = turn_on()
        app = subprocess.Popen([arguments.gui, "--software", "--selftest-ask"], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                               stderr=subprocess.DEVNULL, text=True, encoding="utf-8", env=environment)

        def ask(expression: str):
            app.stdin.write(expression + "\n")
            app.stdin.flush()
            for line in app.stdout:
                if line.startswith("["):
                    return json.loads(line)[0]
                assert "Error" not in line, line
            raise AssertionError("the app ended")

        def until(expression: str, seconds: float = 60) -> None:
            end = time.monotonic() + seconds
            while not ask(expression):
                assert time.monotonic() < end, f"{expression}: not in {seconds:.0f} s; {shown()}"
                time.sleep(0.1)

        def shown() -> str:
            return ask(f"(function (view) {{ return view.chosenKey + ', at ' + view.current + ' of ' + shelf.count"
                       f" + (view.awaited ? ', waiting' : '') }})({VIEW})")

        try:
            until("app.ftpState === 'available'")
            ask("(function () { window.view = 'games'; window.width = 1600; window.height = 1000; shelf.home() })() || 0")
            until("shelf.count > 0")
            ask("(function () { for (var i = 0; i < shelf.count; ++i) if (shelf.card(i).id === 'console-installed')"
                " { shelf.openCard(i); return } })() || 0")
            until(f"shelf.count === {len(GAMES)} && !shelf.loading")
            ask(f"{VIEW}.selectKey('installed:{GAMES[-1]}')")
            chosen = shown()
            assert chosen == f"installed:{GAMES[-1]}, at 4 of 5", chosen
            turn_off(console)
            until("shelf.gone")
            console = turn_on("--ftp-slow-folder", "app")  # 3 s for each game: it goes with some of them read
            until("shelf.count === 2")
            turn_off(console)
            until("shelf.gone")
            console = turn_on()
            until(f"shelf.count === {len(GAMES)} && !shelf.loading")
            assert shown() == chosen, shown()

            # A save with an earlier copy, a day older: the latest is picked, until the person picks that one.
            ask("window.showSection('saves') || 0")
            until("saves.saves.length === 1 && !saves.busy")
            key = f"{PSID}/{GAMES[0]}/SAVE1"
            ask(f"saves.backup(['{key}']) || 0")
            until("!saves.busy && saves.saves[0].inVault")
            write_save(os.path.join(vault, ".vault", PSID, GAMES[0], "SAVE1", "20260101-100000"), "SAVE1", "a")
            ask("saves.refresh() || 0")
            until("!saves.busy && saves.saves[0].versions === 2")
            ask(f"{first('item.askSend !== undefined')}.askSend(['{key}'], '127.0.0.1') || 0")
            box, stay = first("item.displayText !== undefined && item.count === 2"), first("/others stay on the PC/.test(item.text)")
            until(f"{box} !== null")
            assert ask(f"{box}.currentIndex === 0 && {stay} === null")
            ask(f"({box}.currentIndex = 1) || 0")
            assert ask(f"{stay} !== null")
            ask(f"{first('item.primary === true && /^The game is closed/.test(item.text)')}.clicked() || 0")
            until("!saves.busy && saves.saves[0].sync === 'older'")
            with open(os.path.join(saves, "sdimg_SAVE1"), encoding="ascii") as sent:
                assert sent.read() == "a" * 4096
        finally:
            app.kill()
            app.wait()
            turn_off(console)
    print("The chosen game stayed, and the picked copy went: passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
