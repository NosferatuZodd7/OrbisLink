#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""The game chosen in the library stays chosen when the console goes in the middle of a reading, and comes back.

The window is asked what it shows (orbislink-gui --selftest-ask); the console is the fake one.
"""

from __future__ import annotations

import argparse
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
        config = os.path.join(home, "config", "orbislink")
        os.makedirs(config)
        with open(os.path.join(config, "settings.json"), "w", encoding="utf-8") as out:
            json.dump({"check_for_updates": False, "first_run_done": True, "stable_channel_defaulted": True, "language": "en",
                       "console_name": "Console", "console_address": "127.0.0.1", "http_port": free_port(), "consoles": [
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
        finally:
            app.kill()
            app.wait()
            turn_off(console)
    print("The chosen game stayed: passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
