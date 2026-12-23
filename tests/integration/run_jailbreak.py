#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""Which jailbreak the window shows, against the fake console.

One PS4 whose /data keeps the folders of GoldHEN and nexHEN: nothing answers
(not known which), nexHEN's package server comes up, and the console restarts
into GoldHEN. Reads what the controller publishes to the pages
(orbislink-gui --selftest-jailbreak).
"""

from __future__ import annotations

import argparse
import json
import os
import queue
import subprocess
import sys
import tempfile
import threading
import time

from run_integration import child_env, free_port

ADDRESS = "127.0.0.1"
FTPSRV = "220-Welcome to ftpsrv.elf running on pid 77"
GOLDHEN = "220 GoldHEN v2.4b18 FTP Server ready."


class Window:
    def __init__(self, gui: str, home: str) -> None:
        environment = child_env() | {"QT_QPA_PLATFORM": "offscreen", "HOME": home,
                                     "XDG_CONFIG_HOME": os.path.join(home, "config")}
        self.process = subprocess.Popen([gui, "--software", "--selftest-jailbreak"], stdout=subprocess.PIPE,
                                        stderr=subprocess.DEVNULL, text=True, encoding="utf-8", env=environment)
        self.lines: queue.Queue[dict] = queue.Queue()
        self.seen: dict = {}
        threading.Thread(target=self._read, daemon=True).start()

    def _read(self) -> None:
        for line in self.process.stdout:
            if line.startswith("{"):
                self.lines.put(json.loads(line))

    def wait(self, what: str, wanted, seconds: float) -> None:
        """Until the published state is `wanted`."""
        end = time.monotonic() + seconds
        while time.monotonic() < end:
            try:
                self.seen = self.lines.get(timeout=1)
            except queue.Empty:
                continue
            if wanted(self.seen):
                print(f"[ok]   {what}", flush=True)
                return
        raise AssertionError(f"{what}: not in {seconds:.0f} s, last {self.seen}")


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--gui", required=True)
    parser.add_argument("--mock", required=True)
    arguments = parser.parse_args()

    running: list[subprocess.Popen] = []

    def mock(*options: str) -> None:
        process = subprocess.Popen([sys.executable, arguments.mock, "--print-ports", *options],
                                   stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True, env=child_env())
        running.append(process)
        process.stdout.readline()

    def stop() -> None:
        while running:
            process = running.pop()
            process.kill()
            process.wait()

    with tempfile.TemporaryDirectory(prefix="orbislink-jailbreak-") as home:
        root = os.path.join(home, "console")
        for folder in ("GoldHEN", "nexHEN"):
            os.makedirs(os.path.join(root, "data", folder))
        ftp, api = str(free_port()), str(free_port())
        os.makedirs(os.path.join(home, "config", "orbislink"))
        with open(os.path.join(home, "config", "orbislink", "settings.json"), "w", encoding="utf-8") as settings:
            json.dump({"check_for_updates": False, "first_run_done": True, "console_name": "PS4 Sala",
                       "console_address": ADDRESS, "ftp_port": int(ftp), "installer_port": int(api),
                       "consoles": [{"name": "PS4 Sala", "address": ADDRESS, "type": "ps4"}]}, settings)

        def shows(name: str, version: str, klog: set[str]):
            return lambda seen: (seen["jailbreaks"].get(ADDRESS) == name and seen["versions"].get(ADDRESS) == version
                                 and {key for key, value in seen["klog"].items() if value == "supported"}
                                 == klog | {"generic"})

        mock("--ftp-port", ftp, "--no-api", "--root", root, "--ftp-greeting", FTPSRV)
        window = Window(arguments.gui, home)
        try:
            window.wait("both folders and no answer: not known which", shows("HEN", "", set()), 40)
            note = window.seen["notes"][ADDRESS]
            assert "GoldHEN, nexHEN" in note, note
            mock("--ftp-port", "0", "--api-port", api, "--nexhen", "--root", os.path.join(home, "api"))
            window.wait("nexHEN's package server came up: nexHEN", shows("nexHEN", "", {"nexhen"}), 90)
            assert not window.seen["notes"][ADDRESS], window.seen["notes"]
            stop()
            window.wait("the console restarts", lambda seen: seen["ftp"].get(ADDRESS) is False, 40)
            mock("--ftp-port", ftp, "--api-port", api, "--root", root, "--ftp-greeting", GOLDHEN)
            window.wait("back with GoldHEN, nexHEN's folder left: GoldHEN",
                        shows("GoldHEN", "2.4b18", {"goldhen"}), 40)
        finally:
            window.process.kill()
            window.process.wait()
            stop()
    return 0


if __name__ == "__main__":
    sys.exit(main())
