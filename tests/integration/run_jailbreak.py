#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""Which jailbreak and which installer the window shows, against the fake console.

One PS4 whose /data keeps the folders of GoldHEN and nexHEN, and restarts with
one, the other and none: the name, the version, the installer and the kernel
log follow, and nothing of the one before stays. A second console, not in use,
does the same, with its FTP port open but silent. Then a PS5 where nothing
answers: how to turn an installer on names each jailbreak's way; and one with nexHEN, whose installer is
found on 9090 and kept for it, but not asked on a PS4 that has its address by then. Reads what the controller publishes to the pages
(orbislink-gui --selftest-jailbreak).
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

from run_consoles import App
from run_integration import child_env, free_port, make_test_pkg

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

        def shows(name: str, version: str, installer: str, klog: set[str]):
            return lambda seen: (seen["jailbreaks"].get(ADDRESS) == name and seen["versions"].get(ADDRESS) == version
                                 and seen["installer"] == installer
                                 and {key for key, value in seen["klog"].items() if value == "supported"}
                                 == klog | {"generic"})

        def note() -> str:
            return window.seen["notes"][ADDRESS]

        ftp_only = ("--ftp-port", ftp, "--no-api", "--root", root, "--ftp-greeting")
        api_only = ("--ftp-port", "0", "--api-port", api, "--root", api_root)
        mock("ftp", *ftp_only, FTPSRV)
        if two:
            mock("other", "--host", OTHER, "--ftp-port", ftp, "--api-port", api, "--root", root, "--ftp-greeting", GOLDHEN)
        window = Window(arguments.gui, home)
        try:
            window.wait("both folders and no answer: not known which", shows("HEN", "", "", set()), 40)
            assert "GoldHEN, nexHEN" in note(), note()
            ways = window.seen["ways"]
            assert "Remote Package Installer" in ways and "package server" in ways, ways
            if two:
                window.wait("the other console: GoldHEN",
                            lambda seen: seen["jailbreaks"].get(OTHER) == "GoldHEN"
                            and seen["versions"].get(OTHER) == "2.4b18", 40)
                mock("other", "--host", OTHER, "--ftp-port", "0", "--api-port", api, "--root", root, "--nexhen")
                silent = socket.create_server((OTHER, int(ftp)), backlog=128)
            mock("api", *api_only)
            window.wait("the Remote Package Installer answers: it installs, still not known which",
                        shows("HEN", "", "goldhen", set()), 40)
            assert "Remote Package Installer" in note(), note()
            mock("api", *api_only, "--nexhen")
            window.wait("nexHEN's package server came up: nexHEN", shows("nexHEN", "", "nexhen", {"nexhen"}), 40)
            assert not note(), note()
            stop("api")
            mock("ftp", *ftp_only, GOLDHEN)
            mock("api", *api_only)
            window.wait("restarted with GoldHEN, nexHEN's folder left: GoldHEN",
                        shows("GoldHEN", "2.4b18", "goldhen", {"goldhen"}), 40)
            stop("api")
            window.wait("its installer closed: GoldHEN, and only its way to turn it on",
                        shows("GoldHEN", "2.4b18", "", {"goldhen"}), 40)
            assert "package server" not in window.seen["ways"], window.seen["ways"]
            mock("ftp", *ftp_only, FTPSRV)
            mock("api", *api_only, "--nexhen")
            window.wait("restarted with nexHEN: nexHEN", shows("nexHEN", "", "nexhen", {"nexhen"}), 40)
            stop("api")
            window.wait("nothing answers any more: not known which", shows("HEN", "", "", set()), 40)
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
            window.process.kill()
            window.process.wait()
            settings({"name": "Quarto PS5", "address": ADDRESS, "type": "ps5"})
            mock("ftp", "--ftp-port", ftp, "--no-api", "--root", os.path.join(home, "ps5"),
                 "--ftp-greeting", FTPSRV)
            package = os.path.join(home, "exemplo.pkg")
            with open(package, "wb") as out:
                out.write(make_test_pkg.build_pkg("UP0001-CUSA99999_00-ORBISLINKTEST001",
                                                  "Jogo de Exemplo", "gd", "01.00", 64 * 1024))
            with open(os.path.join(home, "config", "orbislink", "queue.json"), "w", encoding="utf-8") as out:
                json.dump({"tasks": [{"id": "q1", "local_path": package, "mode": "direct", "state": "pending",
                                      "title": "Jogo de Exemplo", "title_id": "CUSA99999", "category": "gd",
                                      "total_bytes": os.path.getsize(package)}]}, out)
            window = Window(arguments.gui, home, "--demo-settings-section", "2")
            window.wait("a PS5 where nothing answers: each jailbreak's way to an installer",
                        lambda seen: seen["jailbreaks"].get(ADDRESS) == "HEN" and "DPI v2" in seen["hint"]
                        and "nexHEN" in seen["hint"], 40)
            window.wait("the queue, in a window of the default size, and Settings give the same ways",
                        lambda seen: seen["ways"] and seen["queue"].endswith("\n" + seen["ways"])
                        and seen["probe"].endswith("\n" + seen["ways"]), 40)
            stop("ftp")
            window.wait("its FTP is gone: nothing says what runs", lambda seen: ADDRESS not in seen["jailbreaks"], 40)
            mock("api", *api_only, "--onionhen")
            window.wait("OnionHEN's package installer came up, with no FTP: OnionHEN, and its page to install from",
                        lambda seen: seen["jailbreaks"].get(ADDRESS) == "OnionHEN" and seen["installer"] == ""
                        and f"http://{ADDRESS}:{api}" in seen["ways"] and "DPI v2" not in seen["ways"], 40)
            assert not note(), note()
            window.process.kill()
            window.process.wait()
            stop()
            try:
                with socket.create_server((OTHER, 9090)):
                    pass
            except OSError:
                two = False  # taken here: the unit test asks another port
            if two:
                os.remove(os.path.join(home, "config", "orbislink", "queue.json"))
                os.makedirs(os.path.join(home, "ps5", "data", "nexHEN"))
                settings({"id": "00000001", "name": "Quarto PS5", "address": OTHER, "type": "ps5"})
                kept = os.path.join(home, "config", "orbislink", "settings.json")
                with open(kept, encoding="utf-8") as saved:
                    text = saved.read().replace(f'"console_address": "{ADDRESS}"', f'"console_address": "{OTHER}"')
                with open(kept, "w", encoding="utf-8") as out:
                    out.write(text)
                mock("ftp", "--host", OTHER, "--ftp-port", ftp, "--no-api", "--root", os.path.join(home, "ps5"),
                     "--ftp-greeting", FTPSRV)
                mock("api", "--host", OTHER, "--ftp-port", "0", "--api-port", "9090", "--root", api_root, "--nexhen")
                window = Window(arguments.gui, home)
                window.wait("a PS5 with nexHEN: its installer is found by itself",
                            lambda seen: seen["jailbreaks"].get(OTHER) == "nexHEN" and seen["installer"] == "nexhen", 40)
                end = time.monotonic() + 20
                port = 0
                while port != 9090 and time.monotonic() < end:
                    time.sleep(0.2)
                    with open(kept, encoding="utf-8") as saved:
                        one = json.load(saved)
                    port = one["consoles"][0].get("installer_port")
                assert port == 9090 and one["installer_port"] == int(api), one
                print("[ok]   its port is kept for that console only", flush=True)
                window.process.kill()
                window.process.wait()
                stop("api")
                # Not in use, and GoldHEN that greets there by now: the port kept is its payload loader.
                with open(kept, "w", encoding="utf-8") as out:
                    json.dump(one | {"console_address": ADDRESS}, out)
                mock("ftp", "--host", OTHER, "--ftp-port", ftp, "--no-api", "--root", os.path.join(home, "ps5"),
                     "--ftp-greeting", GOLDHEN)
                with socket.create_server((OTHER, 9090)) as loader:
                    window = Window(arguments.gui, home)
                    window.wait("the same one, not in use, with GoldHEN's FTP", lambda seen: seen["jailbreaks"].get(OTHER) == "GoldHEN", 40)
                    loader.settimeout(3)
                    try:
                        loader.accept()
                        raise AssertionError("GoldHEN's payload loader was asked for nexHEN's queue")
                    except socket.timeout:
                        print("[ok]   its 9090 is not asked", flush=True)
                    window.process.kill()
                    window.process.wait()
                mock("ftp", "--host", OTHER, "--ftp-port", ftp, "--no-api", "--root", os.path.join(home, "ps5"),
                     "--ftp-greeting", FTPSRV)
                one["consoles"][0]["host_id"] = "02005E10000A"
                one["consoles"].append({"id": "00000002", "name": "PS4 Sala", "address": ADDRESS, "type": "ps4",
                                        "host_id": "02005E10000B"})
                with open(kept, "w", encoding="utf-8") as out:
                    json.dump(one, out)
                with open(os.path.join(home, "config", "orbislink", "who-answers.json"), "w", encoding="utf-8") as out:
                    json.dump({OTHER: "02005E10000B"}, out)
                with socket.create_server((OTHER, 9090)) as loader:
                    app = App(arguments.gui, home)
                    try:
                        app.wait("another console answers there", lambda seen: seen["ftp"] and "nother" in seen["said"], 40)
                        app.ask("check")
                        loader.settimeout(5)
                        try:
                            loader.accept()
                            raise AssertionError("a PS4's payload loader was asked for nexHEN's queue")
                        except socket.timeout:
                            print("[ok]   a PS4 that has that PS5's address by now is not asked on 9090", flush=True)
                    finally:
                        app.kill()
        finally:
            window.process.kill()
            window.process.wait()
            stop()
    return 0


if __name__ == "__main__":
    sys.exit(main())
