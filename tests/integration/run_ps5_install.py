#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""A package sent to a PS5 with nexHEN and installed from there: the app says that it is installed, and deletes the copy on the
console, only once the console says that this install ended; the one that a conversion left on this PC goes then too, or once the
console goes on by itself with its own. Also
when the console refuses a path of its own disk (0x80B2150F) after it queued it, when nexHEN stops following what the console
goes on with, and when the person cancels it or closes the app half way."""

import argparse
import json
import os
import subprocess
import sys
import tempfile
import time
import urllib.request

from run_consoles import App
from run_integration import child_env, free_port, make_test_pkg

GOES_ON = "The console is installing it: follow it in its notifications."
OTHER = "/data/not-from-this-app.pkg"


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--gui", required=True)
    parser.add_argument("--mock", required=True)
    arguments = parser.parse_args()
    # The last two: which copies stay, the console's and this PC's.
    for how, paths, seconds, ends, there, here in (
            ("installed from where it was put", "install", 0, "Installation complete.", False, False),
            ("refused by its path, installed from this PC", "refuse", 0, "Installation complete.", False, False),
            ("refused by its path, handed to the console from this PC", "refuse-hand-over", 0, GOES_ON, False, True),
            ("handed to the console, which goes on", "hand-over", 4, GOES_ON, True, False),
            ("no longer followed by nexHEN, the console goes on", "no-progress", 4, GOES_ON, True, False),
            ("cancelled", "install", 5, "Cancelled by the user.", True, True),
            ("the app closed half way", "install", 5, "Installation complete.", False, False)):
        refused = paths.startswith("refuse")
        with tempfile.TemporaryDirectory() as home:
            root, config = os.path.join(home, "console"), os.path.join(home, "config", "orbislink")
            made = os.path.join(home, "made")
            for folder in (root, config, made):
                os.makedirs(folder)
            package = os.path.join(made, "game.pkg")
            with open(package, "wb") as out:
                out.write(make_test_pkg.build_pkg("UP0001-SLES00001_00-ORBISLINKTEST001", "A disc", "gd", "01.00", 300000))
            heard_in = os.path.join(home, "console.out")
            with open(heard_in, "w", encoding="utf-8") as out:
                mock = subprocess.Popen(
                    [sys.executable, arguments.mock, "--ftp-port", str(free_port()), "--api-port", str(free_port()), "--root", root,
                     "--print-ports", "--nexhen", "--paths", paths, "--install-seconds", str(seconds)],
                    stdout=out, text=True, encoding="utf-8", env=child_env())

            def heard(words: str = "", wait: float = 0) -> str:
                end = time.monotonic() + wait
                while True:
                    with open(heard_in, encoding="utf-8") as said:
                        text = said.read()
                    if words in text or time.monotonic() > end:
                        return text
                    time.sleep(0.05)

            app = None
            try:
                ports = json.loads(heard("\n", 20).splitlines()[0])
                with open(os.path.join(config, "settings.json"), "w", encoding="utf-8") as out:
                    json.dump({"check_for_updates": False, "first_run_done": True, "stable_channel_defaulted": True,
                               "console_name": "PS5", "console_address": "127.0.0.1", "install_after_upload": True,
                               "delete_from_console_after_install": True, "convert_output_folder": made,
                               "http_port": free_port(), "http_bind_address": "127.0.0.1",
                               "consoles": [{"name": "PS5", "address": "127.0.0.1", "type": "ps5",
                                             "ftp_port": ports["ftp_port"], "installer_port": ports["api_port"]}]}, out)
                # As a conversion left it: made here, and on its way to the console.
                with open(os.path.join(config, "conversions.json"), "w", encoding="utf-8") as out:
                    json.dump([{"title": "A disc", "platform": "ps2", "path": "/not/there.iso", "install": True,
                                "pkgPath": package, "packages": {package: ""}}], out)
                app = App(arguments.gui, home)
                app.wait("it answers", lambda seen: seen["ftp"] and seen["installer"])
                app.ask("send " + package)
                if how in ("cancelled", "the app closed half way"):
                    app.wait("it is being installed", lambda seen: any(job["state"] == "installing" for job in seen["jobs"]))
                    time.sleep(2.5)  # nexHEN looks at its queue once a second
                    if how == "cancelled":
                        app.ask("cancel A disc")
                    else:
                        app.quit()
                        assert os.path.exists(package), "the package went with the app"
                        assert "cancelled" not in heard(), heard()
                        app = App(arguments.gui, home)
                app.wait("it ends", lambda seen: seen["jobs"] and not seen["busy"]
                         and all(job["state"] != "installing" for job in seen["jobs"]))
                assert len(app.seen["jobs"]) == 2, app.seen["jobs"]
                assert app.seen["jobs"][0]["message"].startswith(ends), app.seen["jobs"]
                end = "cancelled" if how == "cancelled" else "installed"
                if not refused:
                    heard("console: ", 10)
                if how == "installed from where it was put":  # nexHEN's list shows what others gave it, not this app's again
                    urllib.request.urlopen(urllib.request.Request(f"http://127.0.0.1:{ports['api_port']}/api/install",
                                                                  json.dumps({"target": OTHER}).encode()), timeout=10).close()
                    app.wait("only the other's is in nexHEN's list", lambda seen: seen["nexHen"] == [OTHER])
                    time.sleep(1.5)
                    app.wait("and stays so", lambda seen: seen["nexHen"] == [OTHER])
                assert "queued" not in app.seen["status"], app.seen["status"]
                app.quit()
                app = None
            finally:
                if app:
                    app.kill()
                mock.terminate()
                mock.wait(timeout=10)
            text = "".join(line for line in heard().splitlines(True) if OTHER not in line)
            left = [name for _, _, files in os.walk(os.path.join(root, "data", "orbislink")) for name in files if name.endswith(".pkg")]
            assert text.count("nexHEN: asked for") == 1 and ("Installer: asked for" in text) == refused, text
            assert ("refused" in text) == refused, text
            assert refused or (f" {end}\n" in text and "went while" not in text), text
            assert bool(left) == there, left
            assert os.path.exists(package) == here, "the package on this PC"
            print(f"[ok]   {how}", flush=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
