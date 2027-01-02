#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""Cheats, Payloads and the help texts for each enabler, against the fake console.

nexHEN, OnionHEN and etaHEN, known by what answers or by their folders in /data, with the console's type saved or not. What
counts is what is on the console's disk afterwards, what the pages are given and what the window shows of it
(orbislink-gui --selftest-ask).
"""

from __future__ import annotations

import argparse
import base64
import functools
import hashlib
import http.server
import json
import os
import queue
import socket
import struct
import subprocess
import sys
import tempfile
import threading
import time

from run_integration import child_env, free_port

FTPSRV = "220-Welcome to ftpsrv.elf running on pid 77"
ELF = b"\x7fELF\x02\x01\x01" + bytes(2000)
CHEAT = b'{"name":"Game","id":"CUSA00001","version":"01.00","mods":[{"name":"Lives"}]}'
FIRST, SECOND = "CUSA00001_01.00.json", "CUSA00001_01.05.json"
NEW = ELF + b"new"
# Every item of the window under one, for the expressions that look at what is drawn.
ITEMS = ("(function all(item, found) { found.push(item); for (var i = 0; i < item.children.length; ++i)"
         " all(item.children[i], found); return found })(window.contentItem, [])")
# The same with what is over the page, the dialogs: from the top, which is further up in Qt 6.10 than in 6.4.
OVER = ITEMS.replace("window.contentItem", "(function top(item) { return item.parent ? top(item.parent) : item })(window.contentItem)")
# The one on top: a question's own "Cancel", not a file's under it.
BUTTON = OVER + ".filter(function(item) { return item.text === '%s' && item.clicked && item.visible }).pop()"


# The firmwares the ps5-payload-sdk's list had at 7.61 (payloads/payload_firmware.h).
LISTED = [int(version, 16) for version in
          """0100 0101 0102 0105 0110 0111 0112 0113 0114 0200 0220 0225 0226 0230 0250 0270 0300 0310 0320 0321 0400 0402 0403
          0450 0451 0500 0502 0510 0550 0600 0602 0650 0700 0701 0720 0740 0760 0761""".split()]


def payload_up_to(newest: int) -> bytes:
    """A program that starts as the kit's do: its firmware compared with each of a list, and the end on any other."""
    listed = [*LISTED, newest]
    code = b""
    for index, version in enumerate(listed):
        code += b"\x3d" + struct.pack("<I", version << 16) + b"\x0f\x84" + struct.pack("<I", (len(listed) - index - 1) * 11 + 5)
    code += b"\xe9" + struct.pack("<I", 3) + b"\x31\xc0\xc3" + b"\xf4\xc3" + bytes(16)
    head = b"\x7fELF\x02\x01\x01".ljust(18, b"\0") + struct.pack("<HIQQQIHHHHHH", 0x3E, 1, 0, 64, 0, 0, 64, 56, 1, 0, 0, 0)
    return head + struct.pack("<IIQQQQQQ", 1, 5, 120, 0, 0, len(code), len(code), 1) + code


class Loader:
    """The console's ELF loader: keeps what it is sent, and starts one that knows the console's firmware, which takes a while."""

    def __init__(self, opens: int, knows: bytes, at: tuple[str, int] = ("127.0.0.1", 0)) -> None:
        self.taken: list[bytes] = []
        self.opens, self.knows, self.running = opens, knows, None
        self.server = socket.create_server(at)
        self.port = self.server.getsockname()[1]
        threading.Thread(target=self._serve, daemon=True).start()

    def _serve(self) -> None:
        while True:
            client = self.server.accept()[0]
            client.settimeout(1)
            taken = b""
            try:
                while part := client.recv(65536):
                    taken += part
            except TimeoutError:
                pass
            if taken:  # else somebody only looked whether it answers
                self.taken.append(taken)
            client.close()
            if taken and taken == self.knows:
                time.sleep(6)
                self.running = socket.create_server(("127.0.0.1", self.opens))


@functools.cache
def loader_at(address: str) -> Loader:
    """A PS5's, on its port until the end of the run: two cases cannot both open it."""
    return Loader(0, b"", (address, 9021))


class Cut:
    """Between the app and the FTP: hangs up on everything for a while, from the first line that has `word` in it."""

    def __init__(self, port: int, behind: int, host: str = "127.0.0.1") -> None:
        self.behind, self.word, self.until, self.lasts = (host, behind), b"", 0.0, 12
        self.heard = 0  # how often the app said something
        self.server = socket.create_server((host, port), backlog=50)
        threading.Thread(target=self._serve, daemon=True).start()

    def down(self) -> bool:
        return time.monotonic() < self.until

    def _serve(self) -> None:
        while True:
            client = self.server.accept()[0]
            if self.down():
                client.close()
                continue
            self.heard += 1
            try:
                console = socket.create_connection(self.behind)
            except OSError:
                client.close()
                continue
            for ends in ((client, console), (console, client)):
                threading.Thread(target=self._pass, args=ends, daemon=True).start()

    def _pass(self, source: socket.socket, target: socket.socket) -> None:
        try:
            while data := source.recv(65536):
                self.heard += 1
                if self.word and self.word in data:
                    self.word, self.until = b"", time.monotonic() + self.lasts
                if self.down():
                    break
                target.sendall(data)
        except OSError:
            pass
        for end in (source, target):
            try:
                end.shutdown(socket.SHUT_RDWR)
            except OSError:
                pass


class Console:
    """The app with one console, and that console."""

    def __init__(self, arguments: argparse.Namespace, files: dict[str, bytes], *flags: str, kind: str = "ps5",
                 view: str = "home", cut: bool = False, on: bool = True, options: tuple[str, ...] = (), firmware: int = 0,
                 others: dict[str, str] = {}, beside: "Console | None" = None, api: int = 0, internet: int = 1) -> None:
        self.folder = tempfile.TemporaryDirectory(prefix="orbislink-enablers-", ignore_cleanup_errors=True)
        home = self.folder.name
        self.mock_script, self.mock, self.data = arguments.mock, None, os.path.join(home, "console", "data")
        os.makedirs(self.data)
        for path, content in files.items():
            self.put(path, content)
        # Another computer's app on the console of `beside`: it is that one's disk and that one's to turn off.
        self.ftp, self.api = (beside.ftp, beside.api) if beside else (free_port(), api or free_port())
        self.cut = None
        if cut:
            outer = free_port()
            self.cut = Cut(outer, self.ftp)
        if on and not beside:
            self.turn_on(*flags)
        config = os.path.join(home, "config", "orbislink")
        os.makedirs(config)
        console = {"name": "Console", "address": "127.0.0.1", "ftp_port": outer if cut else self.ftp, "installer_port": self.api,
                   "firmware": firmware}
        with open(os.path.join(config, "settings.json"), "w", encoding="utf-8") as out:
            json.dump({"check_for_updates": False, "first_run_done": True, "stable_channel_defaulted": True, "language": "en",
                       "console_name": "Console", "console_address": "127.0.0.1", "http_port": free_port(),
                       # The others of the list, by name: their addresses, on the same ports.
                       "consoles": [console | ({"type": kind} if kind else {})]
                       + [console | {"name": name, "address": address, "type": "ps4"} for name, address in others.items()]}, out)
        # The payload list and its files, as kept on this PC.
        kept = os.path.join(home, "cache", "OrbisLink", "OrbisLink", "payloads")
        os.makedirs(os.path.join(kept, "files"))
        payloads = [{"name": name, "filename": f"{name}_{version}.elf", "url": "https://192.0.2.1/x", "version": version,
                     "description": "", "category": "Tools", "checksum": hashlib.sha256(NEW).hexdigest()}
                    for name, version in (("app-dumper", "v1.10"), ("ftpsrv", "v0.22"), ("local", "v1.0"))]
        with open(os.path.join(kept, "catalog.json"), "w", encoding="utf-8") as out:
            json.dump({"payloads": payloads}, out)
        for payload in payloads:
            with open(os.path.join(kept, "files", payload["filename"]), "wb") as out:
                out.write(NEW)
        environment = {key: value for key, value in child_env().items() if "proxy" not in key.lower()} | {
            "QT_QPA_PLATFORM": "offscreen", "HOME": home, "XDG_CONFIG_HOME": os.path.join(home, "config"),
            "XDG_CACHE_HOME": os.path.join(home, "cache"), "ORBISLINK_CHEATS_URL": arguments.cheats,
            # Nothing outside this PC is asked: the payload list is the one kept. `internet`: what answers in its place.
            "https_proxy": f"http://127.0.0.1:{internet}", "http_proxy": f"http://127.0.0.1:{internet}", "no_proxy": "127.0.0.1"}
        self.app = subprocess.Popen([arguments.gui, "--software", "--selftest-ask", "--demo-view", view, *options],
                                    stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True,
                                    encoding="utf-8", env=environment)
        self.lines: queue.Queue[str] = queue.Queue()
        self.said: list[dict] = []
        threading.Thread(target=lambda: [self.lines.put(line) for line in self.app.stdout], daemon=True).start()

    def __enter__(self) -> "Console":
        return self

    def __exit__(self, *_: object) -> None:
        self.app.kill()
        self.app.wait()
        self.turn_off()
        self.folder.cleanup()

    def put(self, path: str, content: bytes = b"") -> None:
        path = os.path.join(self.data, path)
        os.makedirs(path if path.endswith("/") else os.path.dirname(path), exist_ok=True)
        if not path.endswith("/"):
            with open(path, "wb") as out:
                out.write(content)

    def turn_on(self, *flags: str) -> None:
        self.turn_off()
        self.mock = subprocess.Popen(
            [sys.executable, self.mock_script, "--print-ports", "--ftp-port", str(self.ftp), "--api-port", str(self.api),
             "--root", os.path.dirname(self.data), "--ftp-greeting", FTPSRV, *(flags or ("--no-api",))],
            stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True, env=child_env())
        self.mock.stdout.readline()

    def turn_off(self) -> None:
        if self.mock:
            self.mock.kill()
            self.mock.wait()
            self.mock = None

    def ask(self, expression: str):
        self.app.stdin.write(expression + "\n")
        self.app.stdin.flush()
        while True:
            line = self.lines.get(timeout=40)
            if line.startswith('{"'):
                self.said.append(json.loads(line))
            elif line.startswith("["):
                answer = json.loads(line)
                return answer[0] if len(answer) == 1 else answer
            elif "Error" in line:
                raise AssertionError(line)

    def until(self, expression: str, wanted, seconds: float = 40):
        end = time.monotonic() + seconds
        while time.monotonic() < end:
            if wanted(answer := self.ask(expression)):
                return answer
            time.sleep(0.1)
        raise AssertionError(f"{expression}: not in {seconds:.0f} s, last {answer}")

    def runs(self, name: str) -> None:
        self.until('app.jailbreaks["127.0.0.1"] || ""', lambda seen: seen == name)

    def job(self, call: str, on: str) -> str:
        """Does it once the page is free, as its buttons ask, waits for its end and gives what was said of it."""
        # Asked for in the same breath as "is it free": what is asked of a page that began to read meanwhile is not done.
        end = time.monotonic() + 60
        self.said.clear()
        while not self.ask(f"{on}.busy ? false : [{call}, true]"):
            assert time.monotonic() < end, f"{on} stays busy"
            time.sleep(0.1)
            self.said.clear()
        self.until(on + ".busy", lambda busy: not busy, 60)
        return " ".join(entry["said"] for entry in self.said)

    def cheats(self) -> dict[str, bool]:
        """Which of the listed cheats are on the console, with the paths of the others there."""
        self.until("cheats.busy", lambda busy: not busy)
        return ({cheat["consoleName"]: cheat["installed"] for cheat in self.ask("cheats.cheats")}
                | {left["path"]: True for left in self.ask("cheats.otherFiles")})

    def open_cheats(self) -> dict[str, bool]:
        self.ask('cheats.open({ titleId: "CUSA00001", version: "01.00", title: "Game" })')
        return self.cheats()

    def folder_card(self, folder: str) -> dict:
        return next((card for card in self.ask("payloads.folders") if card["id"] == folder), {})

    def read_payloads(self) -> None:
        self.until("payloads.online", bool)
        self.until("payloads.busy", lambda busy: not busy)
        self.job("payloads.refresh()", "payloads")

    def library_does(self, place: str, name: str, action: str) -> None:
        """What a file's button in a place of the library does."""
        self.library_opens(place)
        self.ask(f"(shelf.act({json.dumps(self.library_key(name))}, '{action}'), 0)")

    def library_opens(self, place: str) -> None:
        self.ask("(shelf.onlyGames = false, shelf.home(), 0)")
        self.until("shelf.count > 0 && shelf.level === 'home'", bool)
        self.ask(f"(function () {{ for (var i = 0; i < shelf.count; ++i) if (shelf.card(i).id === '{place}') shelf.openCard(i); return 0 }})()")

    def library_key(self, name: str) -> str:
        return self.until("(function () { for (var i = 0; i < shelf.count; ++i) if (shelf.level !== 'home' && shelf.card(i).name === '"
                          + name + "') return shelf.card(i).key; return '' })()", bool)

    def files(self, below: str = "") -> set[str]:
        return {os.path.relpath(os.path.join(place, name), self.data).replace(os.sep, "/")
                for place, _, names in os.walk(os.path.join(self.data, below)) for name in names}


def cheats_go_to_the_enabler_found_when_the_type_is_not_known(start) -> None:
    for enabler in ("nexHEN", "OnionHEN"):
        with start({enabler + "/": b""}, kind="") as console:
            console.runs(enabler)
            console.open_cheats()
            console.job(f'cheats.installCheat("{FIRST}")', "cheats")
            assert console.files() == {f"{enabler}/cheats/{FIRST}"}, console.files()
            assert console.ask("cheats.enabler") == enabler
            assert not {"GoldHEN", "etaHEN"} & set(os.listdir(console.data)), os.listdir(console.data)


def cheats_follow_the_enabler_while_the_dialog_is_open(start) -> None:
    with start({"etaHEN/": b""}) as console:
        console.runs("etaHEN")
        console.open_cheats()
        console.turn_off()
        console.until("app.jailbreaks", lambda seen: not seen)
        os.rmdir(os.path.join(console.data, "etaHEN"))
        console.put("OnionHEN/")
        console.turn_on()
        console.runs("OnionHEN")
        assert console.ask("cheats.enabler") == "OnionHEN", console.ask("cheats.enabler")
        console.until("app.canUseFtp", bool)
        console.job(f'cheats.installCheat("{FIRST}")', "cheats")
        assert console.files() == {f"OnionHEN/cheats/{FIRST}"}, console.files()


def cheats_nexhen_has_elsewhere_are_listed_and_deleted(start) -> None:
    with start({f"etaHEN/cheats/json/{FIRST}": CHEAT, "etaHEN/cheats/json.txt": f"{FIRST}=Game\nother.json=Other\n".encode(),
                f"nexHEN/cheats/GoldHEN/{SECOND}": CHEAT, "nexHEN/cheats/GoldHEN/CUSA00001_01.09.json": CHEAT},
               "--nexhen") as console:
        console.runs("nexHEN")
        seen = console.open_cheats()
        assert seen == {FIRST: True, SECOND: True, "/data/nexHEN/cheats/GoldHEN/CUSA00001_01.09.json": True}, seen
        console.job(f'cheats.installCheat("{FIRST}")', "cheats")
        assert f"nexHEN/cheats/{FIRST}" in console.files(), console.files()
        for name in (FIRST, SECOND, "CUSA00001_01.09.json"):
            console.job(f'cheats.removeCheat("{name}")', "cheats")
        left = {name for name in console.files() if "/cheats/" in name}
        assert left == {"etaHEN/cheats/json.txt"}, left
        with open(os.path.join(console.data, "etaHEN/cheats/json.txt"), encoding="utf-8") as listed:
            assert listed.read() == "other.json=Other\n"
        assert console.cheats() == {FIRST: False, SECOND: False}, console.cheats()


def cheats_with_the_folders_of_nexhen_and_onionhen(start) -> None:
    with start({f"OnionHEN/cheats/{SECOND}": CHEAT, "nexHEN/": b""}) as console:
        console.runs("HEN")
        assert console.open_cheats() == {FIRST: False, SECOND: True}, console.cheats()
        assert not console.ask("cheats.enablerKnown")
        console.job(f'cheats.installCheat("{FIRST}")', "cheats")
        assert console.files() == {f"OnionHEN/cheats/{FIRST}", f"OnionHEN/cheats/{SECOND}"}, console.files()


def etahen_cheats_as_before(start) -> None:
    # 2.5B's settings file, or none.
    for settings in ({"etaHEN/": b""}, {"etaHEN/config.ini": b"[Settings]\nFTP=1\nDPI_v2=1\n"}):
        with start(settings) as console:
            kept = console.files()
            console.runs("etaHEN")
            for ways in console.ask("[app.installerWays, app.ftpWays]"):
                assert "toolbox, under Services" in ways and "config.ini" not in ways, ways
            console.open_cheats()
            said = console.job(f'cheats.installCheat("{FIRST}")', "cheats")
            assert "Reload cheats" in said and not console.ask("cheats.etaHen3"), said
            assert console.files() - kept == {f"etaHEN/cheats/json/{FIRST}", "etaHEN/cheats/json.txt"}, console.files()
            assert console.cheats() == {FIRST: True, SECOND: False}
            console.job(f'cheats.removeCheat("{FIRST}")', "cheats")
            assert console.files() - kept == {"etaHEN/cheats/json.txt"}, console.files()


# etaHEN 3.0 Beta's settings file, the head of it.
SETTINGS3 = b"# etaHEN configuration\n\n[meta]\nschema_version=1\n\n[ftp]\nautoload=true\nport=2100\n"


def etahen_3_cheats_go_to_its_one_folder(start) -> None:
    old = "etaHEN/cheats/json/"
    with start({"etaHEN/config.ini": SETTINGS3, old + FIRST: CHEAT, "etaHEN/cheats/json.txt": f"{FIRST}=Game\n".encode()}) as console:
        console.runs("etaHEN")
        # The copy 2.5B used is not one 3.0 has: it is listed with the others, and this one can be sent.
        assert console.open_cheats() == {FIRST: False, SECOND: False, f"/data/{old}{FIRST}": True}, console.cheats()
        assert console.ask("cheats.etaHen3") and console.ask("cheats.enabler") == "etaHEN"
        said = console.job(f'cheats.installCheat("{FIRST}")', "cheats")
        assert "when the game's cheats are opened" in said and "Reload" not in said, said
        said = console.job(f'cheats.installCheat("{SECOND}")', "cheats")
        assert console.files() == {"etaHEN/config.ini", "etaHEN/cheats/json.txt", old + FIRST, f"etaHEN/cheats/{FIRST}",
                                   f"etaHEN/cheats/{SECOND}"}, console.files()
        with open(os.path.join(console.data, "etaHEN/cheats/json.txt"), encoding="utf-8") as listed:
            assert listed.read() == f"{FIRST}=Game\n"
        assert console.cheats() == {FIRST: True, SECOND: True}, console.cheats()
        # Off the console is every copy.
        console.job(f'cheats.removeCheat("{FIRST}")', "cheats")
        assert console.files() == {"etaHEN/config.ini", "etaHEN/cheats/json.txt", f"etaHEN/cheats/{SECOND}"}, console.files()


def etahens_settings_not_read_are_not_taken_for_another_version(start) -> None:
    kept = {"etaHEN/config.ini": SETTINGS3}
    for lasts in (2, 5, 8, 12):
        with start(kept, cut=True) as console:
            console.runs("etaHEN")
            console.open_cheats()
            assert console.ask("cheats.etaHen3")
            console.cut.word, console.cut.lasts = b"RETR config.ini", lasts
            said = console.job(f'cheats.installCheat("{FIRST}")', "cheats")
            new = console.files() - set(kept)
            if console.said[-1]["error"]:
                assert "could not be sent" in said and not new, (lasts, said, new)
            else:  # asked again, and read
                assert new == {f"etaHEN/cheats/{FIRST}"}, (lasts, said, new)
            # The list: the same, until it can be read.
            time.sleep(max(0.0, console.cut.until - time.monotonic()))
            console.cut.word, console.cut.lasts = b"RETR config.ini", 12
            console.job("cheats.reload()", "cheats")
            assert not console.ask("cheats.consoleRead") and console.ask("cheats.etaHen3"), lasts
            time.sleep(max(0.0, console.cut.until - time.monotonic()))
            console.job("cheats.reload()", "cheats")
            assert console.ask("cheats.consoleRead") and console.ask("cheats.etaHen3"), lasts


def what_depends_on_the_firmware_is_said_for_it(start) -> None:
    with start({}, firmware=0x1442) as console:
        assert "storage repair" in console.ask("app.restModeWarning('127.0.0.1')")
        assert console.ask("app.restModeWarning('192.0.2.1')") == ""
        hints = {version: console.ask(f"app.ps5StartHint({version})") for version in (0, 0x1160, 0x1360, 0x1400, 0x1442, 0x1443)}
        for version in (0x1400, 0x1442):
            assert "kstuff-14xx.elf" in hints[version] and "FPKG patch installed successfully" in hints[version], hints[version]
        assert "1.06 crashes" in hints[0x1360] and "14xx" not in hints[0x1360], hints[0x1360]
        assert "1.06 crashes" in hints[0x1160] and "1.06" not in hints[0] + hints[0x1443], hints
    with start({}, firmware=0x1500) as console:
        assert "14.00 and newer" in console.ask("app.restModeWarning('127.0.0.1')")
    for kind, firmware in (("ps5", 0x1360), ("ps5", 0), ("ps4", 0x1400)):
        with start({}, kind=kind, firmware=firmware) as console:
            assert console.ask("app.restModeWarning('127.0.0.1')") == "", (kind, firmware)


def a_ps5_known_by_its_enabler_gets_a_ps5s_installer_help(start) -> None:
    with start({"OnionHEN/": b""}, kind="") as console:
        console.runs("OnionHEN")
        text = console.ask("app.installerHelpText")
        assert "PS4" not in text and "Prospero Manager" in text, text


def a_folder_left_by_another_enabler_says_so(start) -> None:
    with start({"etaHEN/": b"", "nexHEN/payloads/z.elf": ELF}, "--dpi-v2", view="payloads") as console:
        console.runs("etaHEN")
        console.read_payloads()
        texts = console.ask(ITEMS + ".filter(function(item) { return item.visible && item.text !== undefined })"
                            ".map(function(item) { return item.text })")
        assert any("runs etaHEN, not nexHEN" in text for text in texts), texts


def the_drop_window_holds_its_text(start) -> None:
    with start({}, on=False, options=("--demo-overlay",)) as console:
        console.until("app.ftpState", lambda state: state in ("unavailable", "not-applicable"))
        time.sleep(0.5)
        # What each of the two targets says, whole inside it.
        tall = console.ask(ITEMS + '.filter(function(item) { return item.objectName === "ftpZone" || item.objectName === "installZone" })'
                           ".map(function(zone) { return [zone.height, zone.contentTop, zone.contentHeight] })")
        assert len(tall) == 2 and all(0 <= top and 0 < text and top + text <= zone for zone, top, text in tall), tall


def the_payloads_head_stays_in_the_window(start) -> None:
    for kind, files in (("ps5", None), ("", {"nexHEN/payloads/a.elf": ELF})):
        with start(files or {}, kind=kind, on=files is not None) as console:
            console.ask("(window.width = 1100, window.height = 700)")
            console.until("app.ftpState", lambda state: state not in ("unknown", "checking"))
            if files:
                console.runs("nexHEN")
            time.sleep(1)  # laid out once while hidden, as when it is opened from the menu
            console.ask('window.view = "payloads"')
            time.sleep(1.5)
            right = console.ask(ITEMS + '.filter(function(item) { return item.visible && item.text === "Send from this PC…" })'
                                ".map(function(item) { return item.mapToItem(null, item.width, 0).x })")
            width = console.ask("window.width")
            assert right and max(right) < width, (kind, right, width)


def nexhen_says_when_a_payload_it_starts_changed_name(start) -> None:
    with start({"nexHEN/payloads/app-dumper_v1.09.elf": ELF, "nexHEN/payloads.ini": b"app-dumper_v1.09.elf?autoload\n"}) as console:
        console.runs("nexHEN")
        console.read_payloads()
        console.ask("payloads.refreshCatalog()")
        console.until("payloads.catalog.length", bool)
        said = console.job('payloads.installFromCatalog("app-dumper", "nexhen-payloads")', "payloads")
        assert "toolbox" in said, said
        assert "nexHEN/payloads/app-dumper_v1.10.elf" in console.files(), console.files()
        said = console.job('payloads.rename("/data/nexHEN/payloads/app-dumper_v1.10.elf", "b.elf")', "payloads")
        assert "toolbox" in said, said


def a_reading_cut_short_keeps_what_was_shown(start) -> None:
    files = {"nexHEN/payloads/x.elf": ELF, "nexHEN/config.ini": b"a", "ps5_autoloader/a.elf": ELF,
             "ps5_autoloader/autoload.txt": b"a.elf\n", "pldmgr/payloads/repo/x@11/x.elf": ELF, "pldmgr/autoload.txt": b"repo/x@11\n"}
    with start(files, "--nexhen", cut=True) as console:
        console.runs("nexHEN")
        console.read_payloads()
        shown = "[payloads.folders, payloads.configs]"
        before = console.ask(shown)
        assert any(card["id"] == "autoloader" and card["exists"] for card in before[0]), before
        console.cut.word = b"ps5_autoloader"
        said = console.job("payloads.refresh()", "payloads")
        assert console.ask(shown) == before, console.ask(shown)
        assert said and console.said[-1]["error"], console.said


def only_a_copy_that_can_be_updated_counts_as_an_update(start) -> None:
    slot = {"pldmgr/payloads/repo/ftpsrv@11/ftpsrv_v0.21.elf": ELF,
            "pldmgr/payloads/repo/ftpsrv@11/meta.json": b'{"name":"ftpsrv","version":"v0.21","filename":"ftpsrv_v0.21.elf"}'}
    with start({"etaHEN/payloads/ftpsrv_v0.21.elf": ELF} | slot) as console:
        console.runs("etaHEN")
        console.read_payloads()
        console.ask("payloads.refreshCatalog()")
        entry = 'payloads.catalog.filter(function(p) { return p.name === "ftpsrv" })[0]'
        seen = console.until(entry, bool)
        assert seen["update"] and seen["installedVersion"] == "v0.21", seen
        console.job('payloads.installFromCatalog("ftpsrv", "etahen-payloads")', "payloads")
        seen = console.ask(entry)
        assert not seen["update"] and seen["installedVersion"] == "v0.22", seen


def what_the_console_says_is_shown_as_text(start) -> None:
    asked = []

    class Pictures(http.server.BaseHTTPRequestHandler):
        def do_GET(self) -> None:
            asked.append(self.path)
            self.send_error(404)

        def log_message(self, *_: object) -> None:
            pass

    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Pictures)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    picture = f"<img src='http://127.0.0.1:{server.server_port}/v.png' width=400 height=300>"
    files = {"etaHEN/payloads/f,g<b>bold.elf": ELF, "pldmgr/payloads/repo/x@11/ftpsrv.elf": ELF,
             "pldmgr/payloads/repo/x@11/meta.json": json.dumps({"name": "ftpsrv", "version": picture}).encode(),
             "pldmgr/payloads/repo/y@11/y.elf": ELF,
             "pldmgr/payloads/repo/y@11/meta.json": json.dumps({"name": "y", "version": "1" * 400}).encode()}
    with start(files, view="payloads") as console:
        console.ask("(window.width = 1100, window.height = 700)")
        console.runs("etaHEN")
        console.read_payloads()
        console.ask("payloads.refreshCatalog()")
        console.until("payloads.catalog.length", bool)
        texts = ITEMS + (".filter(function(item) { return item.textFormat !== undefined && item.text.indexOf('%s') >= 0 })"
                         ".map(function(item) { return item.textFormat })")
        for part in ("<b>bold", "<img"):
            formats = console.until(texts % part, bool)
            assert set(formats) == {0}, (part, formats)  # Text.PlainText
        # The files' own buttons: Run and "⋯".
        right = console.ask(ITEMS + '.filter(function(item) { return item.visible && ["play", "more"].indexOf(item.iconName) >= 0 })'
                            ".map(function(item) { return item.mapToItem(null, item.width, 0).x })")
        assert right and max(right) < console.ask("window.width"), right
        # The library's cards name the version too.
        page = ITEMS + ".filter(function(item) { return item.tab !== undefined && item.unknownKind !== undefined })[0]"
        console.ask(f"({page}.tab = 1)")
        assert set(console.until(texts % "<img", bool)) == {0}
        time.sleep(0.5)
    server.shutdown()
    assert not asked, asked


def a_name_that_payload_manager_keeps_for_itself(start) -> None:
    with start({"pldmgr/payloads/a/a.elf": ELF}) as console:
        console.runs("HEN")
        console.read_payloads()
        local = os.path.join(console.folder.name, "local.elf")
        with open(local, "wb") as out:
            out.write(ELF)
        console.job(f"payloads.upload('pldmgr', ['{local}'])", "payloads")
        console.ask("payloads.refreshCatalog()")
        console.until("payloads.catalog.length", bool)
        console.ask("payloads.installFromCatalog('local', 'pldmgr')")  # the one there says no version: asked about first
        assert not console.ask("payloads.busy")
        console.job("payloads.installFromCatalog('local', 'pldmgr', 'local.elf', 'v1.0')", "payloads")
        card = console.folder_card("pldmgr")
        assert not card["readOnly"], card  # and the one installed took the place of the one added
        assert {file["path"] for file in card["files"]} == {
            f"/data/pldmgr/payloads/{path}" for path in ("a/a.elf", "local_/local_v1.0.elf")}, card


def a_payload_that_does_not_know_the_firmware_is_asked_about(start) -> None:
    old, new = payload_up_to(0x1422), payload_up_to(0x1442)
    button = OVER + ".filter(function(item) { return item.text === 'Send anyway' && item.clicked })[0]"
    for kind in ("ps5", "ps4"):
        # Of the ports the app knows a payload opens, one that nothing else uses here.
        loader = Loader(8082, new)
        with start({}, kind=kind, firmware=0x1442) as console:
            console.until("payloads.ps5Firmware", lambda seen: seen == (0x1442 if kind == "ps5" else 0))
            assert console.ask("klog.klogsrvTooOld") == (kind == "ps5")
            path = os.path.join(console.folder.name, "garlic-savemgr_v1.elf")

            def send(content: bytes) -> str:
                with open(path, "wb") as out:
                    out.write(content)
                # While the page reads the folders: it goes right after.
                return console.job(f"[payloads.refresh(), payloads.sendFromPc('{path}', {loader.port})]", "payloads")

            if kind == "ps4":  # sent as ever, and nothing asked of the console afterwards
                said = send(old)
                assert loader.taken == [old] and "garlic-savemgr_v1.elf sent to the console." in said, said
                continue
            send(old)
            console.until(f"!!({button} && {button}.visible)", bool)
            asked = console.ask("payloads.output").pop()
            assert "up to 14.22" in asked and "has 14.42" in asked and not loader.taken, (asked, loader.taken)
            # Also when the page began to read the folders meanwhile.
            console.until("payloads.online", bool)
            said = console.job(f"[payloads.refresh(), {button}.clicked()]", "payloads")
            assert loader.taken == [old] and "seems not to have started" in said and "14.42" in said, said
            said = send(new)
            assert loader.taken == [old, new] and "started on the console (port 8082)" in said, said
            loader.running.close()
            # A list that is not there says nothing, and neither does the app.
            said = send(ELF)
            assert loader.taken[2:] == [ELF] and "seems not to have started" in said, said


def run_in_the_library_is_asked_about_and_goes_to_the_console_in_use(start) -> None:
    old = payload_up_to(0x1422)
    button = OVER + ".filter(function(item) { return item.text === 'Send anyway' && item.clicked })[0]"
    here, other = loader_at("127.0.0.1"), loader_at("127.0.0.2")
    with start({"OrbisLinkFPKG/there.elf": old}, firmware=0x1442, others={"Other": "127.0.0.2"}) as console:
        folder = os.path.join(console.folder.name, "Payloads")
        os.makedirs(folder)
        with open(os.path.join(folder, "mine.elf"), "wb") as out:
            out.write(old)
        console.until("app.ftpState", lambda state: state == "available")
        console.ask(f"(shelf.addFolder({json.dumps('file://' + folder)}), 0)")
        mine = console.until(f"(shelf.locations.filter(function (one) {{ return one.path === {json.dumps(folder)} }})[0] || {{}}).id || ''", bool)
        for place, name, action in ((mine, "mine.elf", "runPayload"), ("console-library", "there.elf", "run")):
            # Another console was being looked at on the Payloads page.
            console.ask("(payloads.setTarget('127.0.0.2'), 0)")
            taken = len(here.taken)
            console.library_does(place, name, action)
            console.until(f"!!({button} && {button}.visible)", bool)
            assert len(here.taken) == taken, "sent before the answer"
            console.ask(f"({button}.clicked(), 0)")
            console.until("payloads.busy", lambda busy: not busy and len(here.taken) > taken)
            assert here.taken[taken:] == [old] and not other.taken, (place, len(here.taken), len(other.taken))


def an_answer_is_about_the_payload_it_was_asked_for(start) -> None:
    button = OVER + ".filter(function(item) { return item.text === 'Send anyway' && item.clicked })[0]"
    first, second = payload_up_to(0x1422), payload_up_to(0x1300)
    loader = loader_at("127.0.0.1")
    loader.taken.clear()
    with start({"OrbisLinkFPKG/first.elf": first, "OrbisLinkFPKG/second.elf": second}, firmware=0x1442) as console:
        console.until("app.ftpState", lambda state: state == "available")
        console.library_opens("console-library")
        keys = [console.library_key(name) for name in ("first.elf", "second.elf")]
        # The button pressed twice, and another one's before the first is done.
        console.said.clear()
        console.ask("(" + ", ".join("shelf.act(%s, 'run')" % json.dumps(key) for key in (keys[0], keys[0], keys[1])) + ", 0)")
        console.until(f"!!({button} && {button}.visible)", bool)
        assert [entry["error"] for entry in console.said] == [False, True], console.said
        assert console.said[0]["said"] == "Sending first.elf…" and "still running" in console.said[1]["said"], console.said
        console.ask(f"({button}.clicked(), 0)")
        console.until("payloads.busy", lambda busy: not busy and len(loader.taken) > 0)
        time.sleep(2)
        assert loader.taken == [first] and not console.ask(f"!!({button} && {button}.visible)"), [len(one) for one in loader.taken]
        # Over: the other one goes, and is asked about for itself.
        console.ask(f"(shelf.act({json.dumps(keys[1])}, 'run'), 0)")
        console.until(f"!!({button} && {button}.visible)", bool)
        assert len(loader.taken) == 1


def a_kstuff_for_other_firmware_is_asked_about(start) -> None:
    made14 = ELF + b"kelf_notf\0"
    for kind, firmware, asks in (("ps5", 0x1442, True), ("ps5", 0x1360, False), ("ps5", 0, False), ("ps4", 0x1442, False)):
        loader = Loader(8082, b"")
        with start({}, kind=kind, firmware=firmware) as console:
            path = os.path.join(console.folder.name, "kstuff-ng_v1.06.elf")
            for content in (ELF, made14):
                with open(path, "wb") as out:
                    out.write(content)
                console.job(f"payloads.sendFromPc('{path}', {loader.port})", "payloads")
                if asks and content == ELF:
                    asked = console.ask("payloads.output").pop()
                    assert "kstuff-14xx.elf" in asked and "has 14.42" in asked and not loader.taken, (asked, loader.taken)
                    console.job("payloads.sendAnyway()", "payloads")
            assert loader.taken == [ELF, made14], (kind, firmware, loader.taken)
    # Before it starts by itself too, where nobody is there to answer.
    asked = OVER + ".filter(function(item) { return item.visible && /^By what is in it/.test(item.text || '') }).length"
    for firmware, content, asks in ((0x1442, ELF, True), (0x1442, made14, False), (0x1360, ELF, False), (0, ELF, False)):
        files = {"ps5_autoloader/kstuff.elf": content, "ps5_autoloader/autoload.txt": b"a.elf\n"}
        with start(files, view="payloads", firmware=firmware) as console:
            console.read_payloads()
            listed = lambda: open(os.path.join(console.data, "ps5_autoloader/autoload.txt"), "rb").read()
            console.job("payloads.setAutoStart('/data/ps5_autoloader/kstuff.elf', true)", "payloads")
            assert console.ask(asked) == (1 if asks else 0), (firmware, asks)
            if asks:
                assert listed() == b"a.elf\n", listed()
                console.job(BUTTON % "Turn on anyway" + ".clicked()", "payloads")
            assert listed() == b"a.elf\nkstuff.elf\n", (firmware, listed())


def one_payload_at_a_time_from_the_list_and_for_another_console_too(start) -> None:
    global NEW
    button = OVER + ".filter(function(item) { return item.text === 'Send anyway' && item.clicked })[0]"
    first, second, kept = payload_up_to(0x1422), payload_up_to(0x1300), NEW
    here, other = loader_at("127.0.0.1"), loader_at("127.0.0.2")
    here.taken.clear()
    other.taken.clear()
    NEW = first  # what the list's maker serves
    try:
        console = start({"OrbisLinkFPKG/second.elf": second}, firmware=0x1442, others={"Other": "127.0.0.2"})
    finally:
        NEW = kept
    with console:
        folder = os.path.join(console.folder.name, "Payloads")
        os.makedirs(folder)
        with open(os.path.join(folder, "mine.elf"), "wb") as out:
            out.write(ELF)
        console.until("app.ftpState", lambda state: state == "available")
        console.ask("(payloads.refreshCatalog(), 0)")
        console.until("payloads.catalog.length", bool)
        console.library_opens("console-library")
        key = json.dumps(console.library_key("second.elf"))
        # Run in the list, and one of the library before the first is over.
        console.said.clear()
        console.ask(f"(payloads.runFromCatalog('app-dumper'), shelf.act({key}, 'run'), 0)")
        console.until(f"!!({button} && {button}.visible)", bool)
        assert [entry["error"] for entry in console.said] == [True] and "still running" in console.said[0]["said"], console.said
        console.ask(f"({button}.clicked(), 0)")
        console.until("payloads.busy", lambda busy: not busy and len(here.taken) > 0)
        assert here.taken == [first], [len(one) for one in here.taken]
        # The same file for the console chosen meanwhile is another send, not the button pressed twice.
        console.ask(f"(shelf.addFolder({json.dumps('file://' + folder)}), 0)")
        mine = console.until(f"(shelf.locations.filter(function (one) {{ return one.path === {json.dumps(folder)} }})[0] || {{}}).id || ''", bool)
        console.library_opens(mine)
        key = json.dumps(console.library_key("mine.elf"))
        console.said.clear()
        console.ask(f"(shelf.act({key}, 'runPayload'), app.selectConsole('127.0.0.2'), shelf.act({key}, 'runPayload'), 0)")
        console.until("payloads.busy", lambda busy: not busy and len(here.taken) > 1)
        assert [entry["error"] for entry in console.said][:2] == [False, True] and "still running" in console.said[1]["said"], console.said
        assert here.taken[1:] == [ELF] and not other.taken, (len(here.taken), len(other.taken))


def an_account_activator_is_asked_about(start) -> None:
    button = BUTTON
    said = OVER + ".filter(function(item) { return item.visible && /^By its name/.test(item.text || '') }).map(function(item) { return item.text })"
    for kind in ("ps5", "ps4"):
        loader = Loader(8082, b"")
        files = {"etaHEN/payloads/offact.elf": ELF, "ps5_autoloader/np-fake-signin.elf": ELF, "ps5_autoloader/autoload.txt": b"a.elf\n",
                 "OrbisLinkFPKG/AIO-Activator.elf": ELF}
        with start(files, kind=kind, view="payloads", firmware=0x1442) as console:
            path = os.path.join(console.folder.name, "AIO-Activator.elf")
            old = payload_up_to(0x1422)
            with open(path, "wb") as out:
                out.write(old)
            console.read_payloads()
            console.job(f"payloads.sendFromPc('{path}', {loader.port})", "payloads")
            if kind == "ps4":  # sent as ever
                assert loader.taken == [old] and not console.ask(said), (loader.taken, console.ask(said))
                continue
            # One question for the firmware too, and nothing sent before the answer.
            asked = console.until(said, bool)
            assert len(asked) == 1 and "auth.dat" in asked[0] and "up to 14.22" in asked[0] and not loader.taken, asked
            console.job(button % "Send anyway" + ".clicked()", "payloads")
            assert loader.taken == [old], loader.taken
            console.until(said, lambda texts: not texts)
            # From the console, and again: asked each time.
            for _ in range(2):
                console.job(f"payloads.sendFromConsole('/data/etaHEN/payloads/offact.elf', {loader.port})", "payloads")
                asked = console.until(said, bool)
                assert "OffAct" in asked[0] and "auth.dat" not in asked[0] and loader.taken == [old], asked
                console.ask(button % "Cancel" + ".clicked()")
                console.until(said, lambda texts: not texts)
            # A second copy in the downloads folder, which the app itself numbers.
            console.job("payloads.download('/data/OrbisLinkFPKG/AIO-Activator.elf')", "payloads")
            copy = console.said[-1]["said"].removeprefix("Saved to ")
            assert copy.endswith("AIO-Activator (2).elf"), copy
            console.job(f"payloads.sendFromPc('{copy}', {loader.port})", "payloads")
            assert "auth.dat" in console.until(said, bool)[0] and loader.taken == [old]
            console.ask(button % "Cancel" + ".clicked()")
            console.until(said, lambda texts: not texts)
            # Under the names a copy gets, and as a plugin.
            for name in ("AIO-Activator.plugin", "AIO-Activator (1)_v0.1.elf", "AIO-Activator - C\u00f3pia.elf"):
                renamed = os.path.join(console.folder.name, name)
                with open(renamed, "wb") as out:
                    out.write(ELF)
                console.job(f"payloads.sendFromPc('{renamed}', {loader.port})", "payloads")
                assert "auth.dat" in console.until(said, bool)[0] and loader.taken == [old], name
                console.ask(button % "Cancel" + ".clicked()")
                console.until(said, lambda texts: not texts)
            # Its switch: off until the answer.
            row = OVER + ".filter(function(item) { return item.switchable !== undefined && item.file.name === '%s' })[0]"
            switch = ITEMS.replace("window.contentItem", row) + ".filter(function(item) { return item.toggled })[0]"
            for name, there in (("offact.elf", "etaHEN/payloads/offact.elf.auto_start"), ("np-fake-signin.elf", "")):
                flip = f"(function(box) {{ box.checked = true; box.toggled(); return box.checked }})({switch % name})"
                before = console.files()
                assert console.ask(flip) is False and len(console.until(said, bool)) == 1 and console.files() == before
                console.job(button % "Turn on anyway" + ".clicked()", "payloads")
                console.until(said, lambda texts: not texts)
                if there:
                    assert console.files() - before == {there}, console.files() - before
            with open(os.path.join(console.data, "ps5_autoloader/autoload.txt"), encoding="utf-8") as listed:
                assert listed.read() == "a.elf\nnp-fake-signin.elf\n"
    # The Library's Run asks on a PS5 known by its enabler only, and not on a PS4.
    for kind, folder in (("", "etaHEN/"), ("ps4", "GoldHEN/")):
        with start({folder: b"", "OrbisLinkFPKG/offact.elf": ELF}, kind=kind, view="games") as console:
            console.runs(folder[:-1])
            console.said.clear()
            console.library_does("console-library", "offact.elf", "run")
            # Nothing listens there: on the PS4 it was tried at once, with no question.
            ended = console.until(f"payloads.busy ? null : [{said}.length, 1]", lambda now: now and (now[0] or console.said))
            assert ended[0] == (0 if kind else 1), (kind, ended)


def release(repository: str, tag: str, *files: str) -> dict:
    """What GitHub's API says of a release, as the app keeps it: read at the time it is asked for, and the day before."""
    return {f"https://api.github.com/repos/{repository}/releases/latest": {"at": int(time.time()) - 86400, "body": json.dumps({
        "tag_name": tag, "published_at": "2026-12-26T10:00:00Z", "assets": [
            {"name": file, "digest": "sha256:" + hashlib.sha256(NEW).hexdigest(),
             "browser_download_url": f"https://github.com/{repository}/releases/download/{tag}/{file}"} for file in files]})}}


def what_was_known_shows_at_once_with_the_kstuffs_apart(start) -> None:
    files = {"ps5_autoloader/kstuff-ng-p2k-1.06.3.elf": ELF, "ps5_autoloader/kstuff.elf": ELF, "ps5_autoloader/ftpsrv_v0.21.elf": ELF,
             "ps5_autoloader/nexHEN-PS5.elf": ELF, "ps5_autoloader/autoload.txt": b"kstuff-ng-p2k-1.06.3.elf\n"}
    with start(files, view="payloads", firmware=0x1442) as console:
        console.read_payloads()
        kept = os.path.join(console.folder.name, "cache", "OrbisLink", "OrbisLink", "payloads")
        with open(os.path.join(kept, "releases.json"), "w", encoding="utf-8") as out:
            json.dump(release("EchoStretch/kstuff-ng", "v1.06", "kstuff-14xx.elf", "kstuff.elf")
                      | release("Pharaoh2k/kstuff-ng-p2k", "v1.06-p2k.4", "kstuff-ng-p2k-1.06.4.elf")
                      | release("ItsJokerZz/nexHEN", "v1.50", "nexHEN-PS4.elf", "nexHEN-PS5.elf")
                      | release("someone/ftpsrv", "v0.23", "ftpsrv.elf"), out)
        # The list's ftpsrv has its author's address and a picture, which this PC has.
        listed, key = os.path.join(kept, "catalog.json"), "ab" * 32
        with open(listed, encoding="utf-8") as read:
            catalog = json.load(read)
        catalog["payloads"][1] |= {"source_direct": "https://github.com/someone/ftpsrv/releases/download/v0.22/ftpsrv.elf",
                                   "last_update": "2026-12-01", "icon_key": key}
        with open(listed, "w", encoding="utf-8") as out:
            json.dump(catalog, out)
        os.makedirs(os.path.join(kept, "pictures"))
        with open(os.path.join(kept, "pictures", key + ".png"), "wb") as out:
            out.write(base64.b64decode("iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mP8z8BQDwAEhQGAhKmMIQAAAABJRU5ErkJggg=="))
        # The folders have the picture before the library is opened.
        console.job("payloads.refresh()", "payloads")
        pictures = {file["name"]: file["picture"] for file in console.folder_card("autoloader")["files"]}
        assert pictures["ftpsrv_v0.21.elf"].endswith(key + ".png") and not pictures["kstuff.elf"], pictures
        page = ITEMS + ".filter(function(item) { return item.tab !== undefined && item.unknownKind !== undefined })[0]"
        console.ask(f"({page}.tab = 1)")
        rows = console.until("payloads.catalogLoading ? [] : payloads.catalog", bool)
        by_name = {row["name"]: row for row in rows}
        assert len(by_name) == len(rows), rows
        # Nothing answers here: what was known stays, and nobody is said to have been asked.
        ftpsrv = by_name["ftpsrv"]
        assert ftpsrv["version"] == "v0.23" and ftpsrv["update"] and ftpsrv["picture"].endswith(key + ".png"), ftpsrv
        assert ftpsrv["from"] == "from its author, newer than the list", ftpsrv
        assert by_name["local"]["from"] == "from the list's mirror", by_name["local"]
        if "kstuff-ng" not in by_name:  # a stable build has none of them
            assert not any("kstuff" in name or name == "nexHEN" for name in by_name), by_name
            return
        p2k = by_name["kstuff-ng-p2k"]
        assert p2k["update"] and (p2k["installedVersion"], p2k["version"]) == ("1.06.3", "1.06.4"), p2k
        for name in ("kstuff-ng", "kstuff-14xx"):
            assert not by_name[name]["installed"] and "Load only one kstuff." in by_name[name]["description"], by_name[name]
        nexhen = by_name["nexHEN"]
        assert nexhen["installed"] and not nexhen["update"] and nexhen["copies"][0]["version"] == "", nexhen
        # Said on the row before anyone presses: of the two files of kstuff-ng, the one for older firmware.
        warned = OVER + (".filter(function(item) { return item.visible && item.wrongFirmware === true })"
                         ".map(function(row) { return row.payload.name })")
        console.ask("(window.height = 1600)")
        console.until(warned, lambda names: names == ["kstuff-ng"])
        # Asked first, as ever: nothing is downloaded before.
        said = console.job("payloads.runFromCatalog('kstuff-ng-p2k')", "payloads")
        assert "only once you agree" in said, said


def another_kstuff_that_starts_by_itself_is_named(start) -> None:
    said = OVER + ".filter(function(item) { return item.visible && /^Already starting by itself/.test(item.text || '') }).map(function(item) { return item.text })"
    page = ITEMS + ".filter(function(item) { return item.tab !== undefined && item.unknownKind !== undefined })[0]"
    here = "ps5_autoloader/"
    files = {here + "kstuff.elf": ELF, here + "nexHEN-PS5.elf": ELF, here + "ftpsrv.elf": ELF, here + "autoload.txt": b"kstuff.elf\n"}
    with start(files, view="payloads", firmware=0x1360) as console:
        listed = lambda: open(os.path.join(console.data, here + "autoload.txt"), "rb").read()
        console.read_payloads()
        kept = os.path.join(console.folder.name, "cache", "OrbisLink", "OrbisLink", "payloads")
        with open(os.path.join(kept, "releases.json"), "w", encoding="utf-8") as out:
            json.dump(release("EchoStretch/kstuff-lite", "v1.11", "kstuff.elf"), out)
        with open(os.path.join(kept, "files", "kstuff-lite_v1.11.elf"), "wb") as out:
            out.write(NEW)
        # Put in the order by hand, where the list is not saved yet.
        console.job(BUTTON % "Order and waits\u2026" + ".clicked()", "payloads")
        console.until(f"{page}.asksAutoStart('nexHEN-PS5.elf', '')", bool)
        assert "kstuff.elf" in console.until(said, bool)[0]
        console.ask(BUTTON % "Cancel" + ".clicked()")
        console.until(said, lambda texts: not texts)
        assert not console.ask(f"{page}.asksAutoStart('ftpsrv.elf', '')")
        # Installed beside it: asked before anything is downloaded, and it starts no more than before.
        console.ask("(payloads.refreshCatalog(), 1)")
        rows = console.until("payloads.catalogLoading ? [] : payloads.catalog", bool)
        if any(row["name"] == "kstuff-lite" for row in rows):  # not in a stable build
            console.ask("(payloads.agreeToFetch('kstuff-lite', 'v1.11'), payloads.installFromCatalog('kstuff-lite', 'autoloader'), 1)")
            asked = console.until(said, bool)[0]
            assert "kstuff.elf" in asked and "kstuff-lite_v1.11.elf does not start by itself until" in asked, asked
            assert here + "kstuff-lite_v1.11.elf" not in console.files()
            console.job(BUTTON % "Install anyway" + ".clicked()", "payloads")
            assert here + "kstuff-lite_v1.11.elf" in console.files() and listed() == b"kstuff.elf\n", listed()
            console.until(said, lambda texts: not texts)
        # Switched on beside it; the other is left as it is.
        console.job("payloads.setAutoStart('/data/ps5_autoloader/ftpsrv.elf', true)", "payloads")
        console.job("payloads.setAutoStart('/data/ps5_autoloader/nexHEN-PS5.elf', true)", "payloads")
        assert "kstuff.elf" in console.until(said, bool)[0] and listed() == b"kstuff.elf\nftpsrv.elf\n", listed()
        console.job(BUTTON % "Turn on anyway" + ".clicked()", "payloads")
        assert listed() == b"kstuff.elf\nftpsrv.elf\nnexHEN-PS5.elf\n", listed()
    # The pair for 14.x: nexHEN 1.50 needs it, and a file that does not say its version is asked about.
    for nexhen, asks in (("nexHEN_v1.50.elf", False), ("nexHEN-PS5.elf", True)):
        files = {here + "kstuff-14xx.elf": ELF + b"kelf_notf\0", here + nexhen: ELF, here + "autoload.txt": nexhen.encode() + b"\n"}
        with start(files, view="payloads", firmware=0x1442) as console:
            console.read_payloads()
            console.job("payloads.setAutoStart('/data/ps5_autoloader/kstuff-14xx.elf', true)", "payloads")
            if asks:
                asked = console.until(said, bool)[0]
                assert nexhen in asked and "nexHEN 2.00 and newer have their own" in asked, asked
                console.job(BUTTON % "Turn on anyway" + ".clicked()", "payloads")
            with open(os.path.join(console.data, here + "autoload.txt"), "rb") as out:
                assert out.read() == nexhen.encode() + b"\nkstuff-14xx.elf\n"
            assert asks or not console.ask(said)


def a_payload_kept_here_is_checked_and_its_row_says_who_gave_it(start) -> None:
    for kind in ("ps5", "ps4"):
        where = "etaHEN/payloads/" if kind == "ps5" else "payloads/"
        with start({where + "ftpsrv.elf": ELF}, kind=kind, view="payloads", firmware=0x1360) as console:
            kept = os.path.join(console.folder.name, "cache", "OrbisLink", "OrbisLink", "payloads")
            with open(os.path.join(kept, "catalog.json"), encoding="utf-8") as read:
                catalog = json.load(read)
            for payload in catalog["payloads"]:
                payload |= {"description": "The list's words.", "source_direct": "https://192.0.2.1/author.elf"}
            with open(os.path.join(kept, "catalog.json"), "w", encoding="utf-8") as out:
                json.dump(catalog, out)
            with open(os.path.join(kept, "files", "local_v1.0.elf.mirror"), "w", encoding="utf-8") as out:
                out.write(hashlib.sha256(NEW).hexdigest())
            with open(os.path.join(kept, "files", "app-dumper_v1.10.elf"), "wb") as out:
                out.write(NEW + b"another file")
            console.ask("(payloads.refreshCatalog(), 1)")
            rows = {row["name"]: row["from"] for row in console.until("payloads.catalogLoading ? [] : payloads.catalog", bool)}
            assert rows["ftpsrv"] == "from its author" and rows["local"] == "from the list's mirror", rows
            console.read_payloads()
            # The list is of PS5 payloads: its words are not for a PS4's file of the same name.
            words = next(file["description"] for card in console.ask("payloads.folders") for file in card["files"])
            assert (words == "The list's words.") == (kind == "ps5"), (kind, words)
            if kind == "ps5":
                before = console.files()
                said = console.job("payloads.installFromCatalog('app-dumper', 'etahen-payloads')", "payloads")
                assert "could not be downloaded" in said and console.files() == before, said


def closing_asks_first_only_while_something_runs(start) -> None:
    asked = OVER + ".filter(function(item) { return item.visible && /Closing stops it/.test(item.text || '') }).map(function(item) { return item.text })"
    for agrees in (True, False):
        with start({}, "--no-api", "--ftp-slow", "20") as console:
            console.until("payloads.online", bool)
            if agrees:
                path = os.path.join(console.folder.name, "big.bin")
                with open(path, "wb") as out:
                    out.write(bytes(1 << 20))
                console.ask(f"app.addPaths(['{path}'], 1)")
                console.until("app.closingQuestion()", bool)
                console.ask("window.close()")
                text = console.until(asked, bool)
                assert "big.bin" in str(text), text
                console.ask(BUTTON % "Cancel" + ".clicked()")
                console.until(asked, lambda texts: not texts)
                assert console.ask("window.visible")
                console.ask("window.close()")
                console.until(asked, bool)
                console.app.stdin.write(BUTTON % "Close" + ".clicked()\n")
            else:
                assert console.ask("app.closingQuestion()") == ""
                console.app.stdin.write("window.close()\n")
            console.app.stdin.flush()
            ended = console.app.wait(15)
            assert ended == 0, f"the app ended with {ended}"


def sending(console: Console) -> None:
    """A file on its way for a good while."""
    console.until("payloads.online", bool)
    path = os.path.join(console.folder.name, "big.bin")
    with open(path, "wb") as out:
        out.write(bytes(1 << 20))
    console.ask(f"app.addPaths(['{path}'], 1)")
    console.until("app.closingQuestion()", bool)


def what_ends_the_app_by_itself_is_not_asked_about(start) -> None:
    with start({}, "--no-api", "--ftp-slow", "20") as console:
        sending(console)
        console.app.stdin.write("Qt.quit()\n")
        console.app.stdin.flush()
        assert console.app.wait(30) == 0


def an_update_waits_for_any_work(start) -> None:
    with start({"big.bin": bytes(1 << 20)}, "--no-api", "--ftp-slow-download", "20") as console:
        console.until("payloads.online", bool)
        console.ask("app.loadDemoUpdate()")
        console.ask("app.ftpPrepareForDrag('/data/big.bin', 'big.bin', 1048576)")
        console.until("app.closingQuestion()", bool)
        console.ask("app.installUpdate()")
        assert "still running" in console.ask("app.updateMessage"), console.ask("app.updateMessage")


def the_question_ends_with_the_work_and_the_window_comes_back_as_it_was(start) -> None:
    asked = OVER + ".filter(function(item) { return item.visible && /Closing stops it/.test(item.text || '') }).length"
    with start({}, "--no-api", "--ftp-slow", "20") as console:
        sending(console)
        for show, visibility in (("showMaximized", 4), ("showNormal", 2)):
            console.ask(f"window.{show}()")
            console.until("window.visibility", lambda seen: seen == visibility)
            console.ask("window.showMinimized()")
            console.until("window.visibility", lambda seen: seen == 3)
            console.ask("window.close()")
            console.until(asked, bool)
            assert console.ask("window.visibility") == visibility, (show, console.ask("window.visibility"))
        console.turn_off()
        console.until("app.closingQuestion()", lambda text: not text, 60)
        console.until(asked, lambda count: not count, 5)
        assert console.ask("window.visible")


TESTS = [
    another_kstuff_that_starts_by_itself_is_named,
    a_payload_kept_here_is_checked_and_its_row_says_who_gave_it,
    what_was_known_shows_at_once_with_the_kstuffs_apart,
    what_ends_the_app_by_itself_is_not_asked_about,
    an_update_waits_for_any_work,
    the_question_ends_with_the_work_and_the_window_comes_back_as_it_was,
    closing_asks_first_only_while_something_runs,
    a_payload_that_does_not_know_the_firmware_is_asked_about,
    run_in_the_library_is_asked_about_and_goes_to_the_console_in_use,
    an_answer_is_about_the_payload_it_was_asked_for,
    one_payload_at_a_time_from_the_list_and_for_another_console_too,
    an_account_activator_is_asked_about,
    cheats_go_to_the_enabler_found_when_the_type_is_not_known,
    cheats_follow_the_enabler_while_the_dialog_is_open,
    cheats_nexhen_has_elsewhere_are_listed_and_deleted,
    cheats_with_the_folders_of_nexhen_and_onionhen,
    etahen_cheats_as_before,
    etahen_3_cheats_go_to_its_one_folder,
    etahens_settings_not_read_are_not_taken_for_another_version,
    what_depends_on_the_firmware_is_said_for_it,
    a_kstuff_for_other_firmware_is_asked_about,
    a_ps5_known_by_its_enabler_gets_a_ps5s_installer_help,
    a_folder_left_by_another_enabler_says_so,
    the_drop_window_holds_its_text,
    the_payloads_head_stays_in_the_window,
    nexhen_says_when_a_payload_it_starts_changed_name,
    a_reading_cut_short_keeps_what_was_shown,
    only_a_copy_that_can_be_updated_counts_as_an_update,
    what_the_console_says_is_shown_as_text,
    a_name_that_payload_manager_keeps_for_itself,
]


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--gui", required=True)
    parser.add_argument("--mock", required=True)
    parser.add_argument("names", nargs="*", help="only these")
    arguments = parser.parse_args()

    with tempfile.TemporaryDirectory(prefix="orbislink-cheats-") as web:
        os.makedirs(os.path.join(web, "json"))
        for name in (FIRST, SECOND):
            with open(os.path.join(web, "json", name), "wb") as out:
                out.write(CHEAT)
        with open(os.path.join(web, "json.txt"), "w", encoding="utf-8") as out:
            out.write(f"{FIRST}=Game\n{SECOND}=Game\n")

        class Lists(http.server.SimpleHTTPRequestHandler):
            def log_message(self, *_: object) -> None:
                pass

        server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), functools.partial(Lists, directory=web))
        threading.Thread(target=server.serve_forever, daemon=True).start()
        arguments.cheats = f"http://127.0.0.1:{server.server_port}/"
        failed = 0
        for test in TESTS:
            if arguments.names and test.__name__ not in arguments.names:
                continue
            began = time.monotonic()
            try:
                test(functools.partial(Console, arguments))
                print(f"[ok]   {test.__name__} ({time.monotonic() - began:.0f} s)", flush=True)
            except (AssertionError, queue.Empty) as wrong:
                failed += 1
                print(f"[FAIL] {test.__name__}: {type(wrong).__name__} {wrong}", flush=True)
        server.shutdown()
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
