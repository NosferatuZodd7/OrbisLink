#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""The window installs a package on a console that hangs up on it.

The fake console asks for the whole package three times and closes the
connection in the middle, as one that restarts or gives up; then it downloads it
for real. The window has to be there still, and the package to arrive whole
(on Linux the first hang-up used to end the program).
"""

from __future__ import annotations

import argparse
import json
import os
import subprocess
import sys
import tempfile
import time

from run_integration import child_env, digest, free_port, make_test_pkg


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--gui", required=True)
    parser.add_argument("--mock", required=True)
    arguments = parser.parse_args()

    with tempfile.TemporaryDirectory(prefix="orbislink-window-install-") as home:
        package = os.path.join(home, "exemplo.pkg")
        with open(package, "wb") as out:
            out.write(make_test_pkg.build_pkg("UP0001-CUSA00000_00-ORBISLINKTEST001", "Jogo de Exemplo", "gd",
                                              "01.00", 24 * 1024 * 1024))
        root = os.path.join(home, "console")
        os.makedirs(root)
        ftp, api = free_port(), free_port()
        mock = subprocess.Popen([sys.executable, arguments.mock, "--print-ports", "--ftp-port", str(ftp),
                                 "--api-port", str(api), "--root", root, "--hang-up", "3"],
                                stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True, env=child_env())
        window = None
        try:
            mock.stdout.readline()
            os.makedirs(os.path.join(home, "config", "orbislink"))
            with open(os.path.join(home, "config", "orbislink", "settings.json"), "w", encoding="utf-8") as out:
                json.dump({"check_for_updates": False, "first_run_done": True, "console_name": "PS4 Sala",
                           "console_address": "127.0.0.1", "ftp_port": ftp, "installer_port": api,
                           "http_bind_address": "127.0.0.1", "http_port": free_port(),
                           "consoles": [{"name": "PS4 Sala", "address": "127.0.0.1", "type": "ps4"}]}, out)
            window = subprocess.Popen(
                [arguments.gui, "--software", "--enqueue", package], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
                env=child_env() | {"QT_QPA_PLATFORM": "offscreen", "HOME": home,
                                   "XDG_CONFIG_HOME": os.path.join(home, "config")})
            downloads = os.path.join(root, "data", "downloads")
            end = time.monotonic() + 90
            while time.monotonic() < end:
                if window.poll() is not None:
                    print(f"[FAIL] the console hung up and the window ended ({window.returncode})", flush=True)
                    return 1
                if any(os.path.getsize(os.path.join(downloads, name)) == os.path.getsize(package)
                       for name in os.listdir(downloads)):
                    break
                time.sleep(0.5)
            received = [digest(os.path.join(downloads, name)) for name in os.listdir(downloads)]
            if received != [digest(package)]:
                print(f"[FAIL] the package did not arrive whole: {len(received)} file(s)", flush=True)
                return 1
            time.sleep(2)
            if window.poll() is not None:
                print(f"[FAIL] the window ended after the install ({window.returncode})", flush=True)
                return 1
            print("[ok]   the console hung up three times, the window is there and the package arrived whole", flush=True)
        finally:
            for process in (window, mock):
                if process:
                    process.kill()
                    process.wait()
    return 0


if __name__ == "__main__":
    sys.exit(main())
