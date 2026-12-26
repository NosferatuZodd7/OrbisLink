#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""A package sent to a PS5 with nexHEN and installed from there: the app says it is installed only once the console does,
also when the console refuses a path of its own disk (0x80B2150F) after it queued it."""

import argparse
import json
import os
import subprocess
import sys
import tempfile

from run_consoles import App, states
from run_integration import child_env, free_port, make_test_pkg


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--gui", required=True)
    parser.add_argument("--mock", required=True)
    arguments = parser.parse_args()
    for refuses in (False, True):
        with tempfile.TemporaryDirectory() as home:
            root, config = os.path.join(home, "console"), os.path.join(home, "config", "orbislink")
            os.makedirs(root)
            os.makedirs(config)
            package = os.path.join(home, "game.pkg")
            with open(package, "wb") as out:
                out.write(make_test_pkg.build_pkg("UP0001-SLES00001_00-ORBISLINKTEST001", "A disc", "gd", "01.00", 300000))
            mock = subprocess.Popen(
                [sys.executable, arguments.mock, "--ftp-port", str(free_port()), "--api-port", str(free_port()), "--root", root,
                 "--print-ports", "--nexhen", *(["--refuse-paths"] if refuses else [])],
                stdout=subprocess.PIPE, text=True, encoding="utf-8", env=child_env())
            app = None
            try:
                ports = json.loads(mock.stdout.readline())
                with open(os.path.join(config, "settings.json"), "w", encoding="utf-8") as out:
                    json.dump({"check_for_updates": False, "first_run_done": True, "stable_channel_defaulted": True,
                               "console_name": "PS5", "console_address": "127.0.0.1", "install_after_upload": True,
                               "http_port": free_port(), "http_bind_address": "127.0.0.1",
                               "consoles": [{"name": "PS5", "address": "127.0.0.1", "type": "ps5",
                                             "ftp_port": ports["ftp_port"], "installer_port": ports["api_port"]}]}, out)
                app = App(arguments.gui, home)
                app.wait("it answers", lambda seen: seen["ftp"] and seen["installer"])
                app.ask("send " + package)
                app.wait("it ends", lambda seen: seen["jobs"] and not seen["busy"])
                newest = app.seen["jobs"][0]
                assert states(app.seen) and newest["state"] == "completed", app.seen["jobs"]
                assert newest["message"].startswith("Installation complete."), app.seen["jobs"]
                app.quit()
                app = None
            finally:
                if app:
                    app.kill()
                mock.terminate()
                heard = mock.stdout.read()
                mock.wait(timeout=10)
            assert ("refused" in heard) == refuses and ("Installer: asked for" in heard) == refuses, heard
            print(f"[ok]   {'refused by its path, installed from this PC' if refuses else 'installed from where it was put'}",
                  flush=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
