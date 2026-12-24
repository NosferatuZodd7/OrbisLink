#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""Which jailbreak the window shows, against the fake console.

One PS4 whose /data keeps the folders of GoldHEN and nexHEN, and restarts with
one, the other and none: the name and the version follow, and nothing of the
one before stays. Whatever answers HTTP on the installer port stays the
installer, nexHEN and an unknown one too. A second console, not in use, does
the same, with its FTP port open but silent. Reads what the controller
publishes to the pages (orbislink-gui --selftest-jailbreak).
"""

from __future__ import annotations

import argparse
import json
import os
import queue
import socket
import subprocess
import sys
import tempfile
import threading
import time

from run_integration import child_env, free_port

ADDRESS = "127.0.0.1"
OTHER = "127.0.0.2"  # the console not in use
FTPSRV = "220-Welcome to ftpsrv.elf running on pid 77"
GOLDHEN = "220 GoldHEN v2.4b18 FTP Server ready."


class Window:
    def __init__(self, gui: str, home: str, *options: str) -> None:
        environment = child_env() | {"QT_QPA_PLATFORM": "offscreen", "HOME": home,
                                     "XDG_CONFIG_HOME": os.path.join(home, "config")}
        self.process = subprocess.Popen([gui, "--software", "--selftest-jailbreak", *options], stdout=subprocess.PIPE,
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
        if self.seen and wanted(self.seen):
            print(f"[ok]   {what}", flush=True)
            return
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

    running: list[tuple[str, subprocess.Popen]] = []

    def mock(part: str, *options: str) -> None:
        """Starts one part of a console, in the place of what it was."""
        stop(part)
        process = subprocess.Popen([sys.executable, arguments.mock, "--print-ports", *options],
                                   stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True, env=child_env())
        running.append((part, process))
        process.stdout.readline()

    def stop(part: str = "") -> None:
        for entry in [entry for entry in running if part in ("", entry[0])]:
            running.remove(entry)
            entry[1].kill()
            entry[1].wait()

    # Not every system has the whole 127.0.0.0/8 (macOS).
    try:
        with socket.create_server((OTHER, 0)):
            two = True
    except OSError:
        two = False

    with tempfile.TemporaryDirectory(prefix="orbislink-jailbreak-") as home:
        root = os.path.join(home, "console")
        api_root = os.path.join(home, "api")
        for folder in ("GoldHEN", "nexHEN"):
            os.makedirs(os.path.join(root, "data", folder))
        with open(os.path.join(root, "data", "etaHEN"), "w", encoding="utf-8"):
            pass  # a file is not a jailbreak's folder
        ftp, api = str(free_port()), str(free_port())
        os.makedirs(os.path.join(home, "config", "orbislink"))

        def settings(*consoles: dict) -> None:
            with open(os.path.join(home, "config", "orbislink", "settings.json"), "w", encoding="utf-8") as out:
                json.dump({"check_for_updates": False, "first_run_done": True, "console_name": consoles[0]["name"],
                           "console_address": ADDRESS, "ftp_port": int(ftp), "ftp_port_ps5": int(ftp),
                           "installer_port": int(api), "consoles": consoles}, out)

        settings({"name": "PS4 Sala", "address": ADDRESS, "type": "ps4"},
                 {"name": "PS4 Quarto", "address": OTHER, "type": "ps4"})

        rpi, nexhen = "HTTP 200", "HTTP 405"

        def shows(name: str, version: str, installer: str):
            return lambda seen: (seen["jailbreaks"].get(ADDRESS) == name and seen["versions"].get(ADDRESS) == version
                                 and seen["installer"] == installer)

        def note() -> str:
            return window.seen["notes"][ADDRESS]

        ftp_only = ("--ftp-port", ftp, "--no-api", "--root", root, "--ftp-greeting")
        api_only = ("--ftp-port", "0", "--api-port", api, "--root", api_root)
        mock("ftp", *ftp_only, FTPSRV)
        if two:
            mock("other", "--host", OTHER, "--ftp-port", ftp, "--api-port", api, "--root", root, "--ftp-greeting", GOLDHEN)
        window = Window(arguments.gui, home)
        try:
            window.wait("both folders and no answer: not known which", shows("HEN", "", ""), 40)
            assert "GoldHEN, nexHEN" in note(), note()
            if two:
                window.wait("the other console: GoldHEN",
                            lambda seen: seen["jailbreaks"].get(OTHER) == "GoldHEN"
                            and seen["versions"].get(OTHER) == "2.4b18", 40)
                mock("other", "--host", OTHER, "--ftp-port", "0", "--api-port", api, "--root", root, "--nexhen")
                silent = socket.create_server((OTHER, int(ftp)), backlog=128)
            mock("api", *api_only)
            window.wait("the Remote Package Installer answers: it installs, still not known which",
                        shows("HEN", "", rpi), 40)
            assert "Remote Package Installer" in note(), note()
            mock("api", *api_only, "--nexhen")
            window.wait("nexHEN's package server came up: nexHEN", shows("nexHEN", "", nexhen), 40)
            assert not note(), note()
            stop("api")
            mock("ftp", *ftp_only, GOLDHEN)
            mock("api", *api_only)
            window.wait("restarted with GoldHEN, nexHEN's folder left: GoldHEN",
                        shows("GoldHEN", "2.4b18", rpi), 40)
            stop("api")
            window.wait("its installer closed: still GoldHEN", shows("GoldHEN", "2.4b18", ""), 40)
            mock("ftp", *ftp_only, FTPSRV)
            mock("api", *api_only, "--nexhen")
            window.wait("restarted with nexHEN: nexHEN", shows("nexHEN", "", nexhen), 40)
            mock("api", *api_only, "--dpi-v2")
            window.wait("an answer in no form a PS4's installer has: not known which, and still an installer",
                        shows("HEN", "", "HTTP 200"), 40)
            stop("api")
            window.wait("nothing answers any more: not known which", shows("HEN", "", ""), 40)
            stop("ftp")
            window.wait("the console is off: no name kept", lambda seen: ADDRESS not in seen["jailbreaks"], 40)
            if two:
                window.wait("the other console, restarted with nexHEN and a silent FTP: nexHEN",
                            lambda seen: seen["jailbreaks"].get(OTHER) == "nexHEN"
                            and seen["versions"].get(OTHER) == "", 90)
                stop("other")
                window.wait("nothing answers there but the silent FTP: not known which",
                            lambda seen: seen["jailbreaks"].get(OTHER) == "HEN", 130)
                silent.close()
        finally:
            window.process.kill()
            window.process.wait()
            stop()
    return 0


if __name__ == "__main__":
    sys.exit(main())
