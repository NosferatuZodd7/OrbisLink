#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""Cheats, Payloads and the help texts for each enabler, against the fake console.

nexHEN, OnionHEN and etaHEN, known by what answers or by their folders in /data, with the console's type saved or not. What
counts is what is on the console's disk afterwards, what the pages are given and what the window shows of it
(orbislink-gui --selftest-ask).
"""

from __future__ import annotations

import argparse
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

    def __init__(self, opens: int, knows: bytes) -> None:
        self.taken: list[bytes] = []
        self.opens, self.knows, self.running = opens, knows, None
        self.server = socket.create_server(("127.0.0.1", 0))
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
            self.taken.append(taken)
            client.close()
            if taken == self.knows:
                time.sleep(6)
                self.running = socket.create_server(("127.0.0.1", self.opens))


class Cut:
    """Between the app and the FTP: hangs up on everything for a while, from the first line that has `word` in it."""

    def __init__(self, port: int, behind: int) -> None:
        self.behind, self.word, self.until = behind, b"", 0.0
        self.server = socket.create_server(("127.0.0.1", port), backlog=50)
        threading.Thread(target=self._serve, daemon=True).start()

    def down(self) -> bool:
        return time.monotonic() < self.until

    def _serve(self) -> None:
        while True:
            client = self.server.accept()[0]
            if self.down():
                client.close()
                continue
            console = socket.create_connection(("127.0.0.1", self.behind))
            for ends in ((client, console), (console, client)):
                threading.Thread(target=self._pass, args=ends, daemon=True).start()

    def _pass(self, source: socket.socket, target: socket.socket) -> None:
        try:
            while data := source.recv(65536):
                if self.word and self.word in data:
                    self.word, self.until = b"", time.monotonic() + 12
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
                 view: str = "home", cut: bool = False, on: bool = True, options: tuple[str, ...] = (), firmware: int = 0) -> None:
        self.folder = tempfile.TemporaryDirectory(prefix="orbislink-enablers-", ignore_cleanup_errors=True)
        home = self.folder.name
        self.mock_script, self.mock, self.data = arguments.mock, None, os.path.join(home, "console", "data")
        os.makedirs(self.data)
        for path, content in files.items():
            self.put(path, content)
        self.ftp, self.api = free_port(), free_port()
        self.cut = None
        if cut:
            outer = free_port()
            self.cut = Cut(outer, self.ftp)
        if on:
            self.turn_on(*flags)
        config = os.path.join(home, "config", "orbislink")
        os.makedirs(config)
        console = {"name": "Console", "address": "127.0.0.1", "ftp_port": outer if cut else self.ftp, "installer_port": self.api,
                   "firmware": firmware}
        with open(os.path.join(config, "settings.json"), "w", encoding="utf-8") as out:
            json.dump({"check_for_updates": False, "first_run_done": True, "stable_channel_defaulted": True, "language": "en",
                       "console_name": "Console", "console_address": "127.0.0.1", "http_port": free_port(),
                       "consoles": [console | ({"type": kind} if kind else {})]}, out)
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
            # Nothing outside this PC is asked: the payload list is the one kept.
            "https_proxy": "http://127.0.0.1:1", "http_proxy": "http://127.0.0.1:1", "no_proxy": "127.0.0.1"}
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
    with start({"etaHEN/": b""}) as console:
        console.runs("etaHEN")
        console.open_cheats()
        console.job(f'cheats.installCheat("{FIRST}")', "cheats")
        assert console.files() == {f"etaHEN/cheats/json/{FIRST}", "etaHEN/cheats/json.txt"}, console.files()
        assert console.cheats() == {FIRST: True, SECOND: False}
        console.job(f'cheats.removeCheat("{FIRST}")', "cheats")
        assert console.files() == {"etaHEN/cheats/json.txt"}, console.files()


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
        # The text's column in each of the two targets, whole inside it.
        tall = console.ask(ITEMS + '.filter(function(item) { return item.objectName === "ftpZone" || item.objectName === "installZone" })'
                           ".map(function(zone) { var column = zone.children[1].children[1];"
                           " return [zone.height, column.height] })")
        assert len(tall) == 2 and all(0 < text < zone for zone, text in tall), tall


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
        right = console.ask(ITEMS + '.filter(function(item) { return item.visible && item.iconName === "download" })'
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


def an_account_activator_is_asked_about(start) -> None:
    button = OVER + ".filter(function(item) { return item.text === '%s' && item.clicked && item.visible })[0]"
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
            # Its switch: off until the answer.
            row = OVER + ".filter(function(item) { return item.about !== undefined && item.modelData && item.modelData.name === '%s' })[0]"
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
    run = "(function(shelf) { shelf.run('run', { key: '', name: 'offact.elf' }) })(" + ITEMS + (
        ".filter(function(item) { return item.pickAll && item.cardsFor })[0])")
    for kind, folder in (("", "etaHEN/"), ("ps4", "GoldHEN/")):
        with start({folder: b""}, kind=kind, view="games") as console:
            console.runs(folder[:-1])
            console.ask(run)
            assert len(console.ask(said)) == (0 if kind else 1), (kind, console.ask(said))


def a_payload_run_from_the_library_is_asked_about_too(start) -> None:
    button = OVER + ".filter(function(item) { return item.text === '%s' && item.clicked && item.visible })[0]"
    said = OVER + ".filter(function(item) { return item.visible && /^This file knows/.test(item.text || '') }).map(function(item) { return item.text })"
    job = "consoleLibrary.jobs.map(function(job) { return job.name + ': ' + job.state })"
    for kind in ("ps5", "ps4"):
        files = {"homebrew/old.elf": payload_up_to(0x1422), "homebrew/new.elf": payload_up_to(0x1442)}
        with start(files, kind=kind, view="games", firmware=0x1442) as console:
            console.until("payloads.online", bool)
            console.ask("shelf.addPlace('/data/homebrew', 'console')")
            console.ask("(shelf.onlyGames = false)")
            cards = "(function(found) { for (var i = 0; i < shelf.count; ++i) found.push(shelf.card(i)); return found })([])"
            at = lambda path: lambda seen: [card for card in seen if card.get("path") == path]
            console.until(cards, at("/data/homebrew"))
            console.ask(f"shelf.openCard({cards}.findIndex(function(card) {{ return card.path === '/data/homebrew' }}))")
            key = {name: at(f"/data/homebrew/{name}")(console.until(cards, at(f"/data/homebrew/{name}")))[0]["key"]
                   for name in ("old.elf", "new.elf")}
            # Nothing listens on the loader's port here: one that goes ends with that.
            console.ask(f"shelf.act('{key['new.elf']}', 'run')")
            console.until(job, lambda jobs: jobs and "new: error" in str(jobs))
            assert not console.ask(said)
            console.ask(f"shelf.act('{key['old.elf']}', 'run')")
            if kind == "ps5":
                asked = console.until(said, bool)
                assert "up to 14.22" in str(asked) and "has 14.42" in str(asked) and "old" not in str(console.ask(job)), asked
                console.ask(button % "Send anyway" + ".clicked()")
            console.until(job, lambda jobs: "old: error" in str(jobs))
            assert not console.ask(said)
            if kind == "ps4":
                continue
            # The answer is about the payload asked about, though it waits and another is asked about meanwhile.
            loader = Loader(8082, b"")
            path = os.path.join(console.folder.name, "garlic-savemgr_v1.elf")
            for knows in (0x1422, 0x1442):
                with open(path, "wb") as out:
                    out.write(payload_up_to(knows))
                console.ask(f"payloads.sendFromPc('{path}', {loader.port})")
                if knows == 0x1422:
                    console.until(said, bool)
                    console.until("payloads.busy", lambda busy: not busy)
            jobs = console.ask("consoleLibrary.jobs.length")
            assert console.ask("payloads.busy")  # the newer one goes, and its port is waited for
            console.ask(button % "Send anyway" + ".clicked()")
            console.until(said, lambda texts: not texts)
            console.ask(f"shelf.act('{key['old.elf']}', 'run')")
            console.until(said, bool)
            console.until("payloads.busy", lambda busy: not busy)
            console.until("[payloads.busy]", lambda _: len(loader.taken) == 2)
            assert loader.taken == [payload_up_to(0x1442), payload_up_to(0x1422)], [len(taken) for taken in loader.taken]
            assert console.ask("consoleLibrary.jobs.length") == jobs, "the second was run with nobody's word"
            # Another console chosen while this one's file is still being read: it is not the one that was meant.
            console.ask(button % "Cancel" + ".clicked()")
            console.until(said, lambda texts: not texts)
            console.ask(f"[shelf.act('{key['old.elf']}', 'run'), app.addConsole('Other', '127.0.0.2', 'ps4')]")
            console.until(said, bool)
            jobs = console.ask("consoleLibrary.jobs.length")
            assert console.ask("app.consoleAddress") == "127.0.0.2"
            console.ask(button % "Send anyway" + ".clicked()")
            console.until(said, lambda texts: not texts)
            assert console.ask("consoleLibrary.jobs.length") == jobs, "sent to another console"


def closing_asks_first_only_while_something_runs(start) -> None:
    asked = OVER + ".filter(function(item) { return item.visible && /Closing stops it/.test(item.text || '') }).map(function(item) { return item.text })"
    button = OVER + ".filter(function(item) { return item.text === '%s' && item.clicked && item.visible })[0]"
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
                console.ask(button % "Cancel" + ".clicked()")
                console.until(asked, lambda texts: not texts)
                assert console.ask("window.visible")
                console.ask("window.close()")
                console.until(asked, bool)
                console.app.stdin.write(button % "Close" + ".clicked()\n")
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
    what_ends_the_app_by_itself_is_not_asked_about,
    an_update_waits_for_any_work,
    the_question_ends_with_the_work_and_the_window_comes_back_as_it_was,
    a_payload_run_from_the_library_is_asked_about_too,
    closing_asks_first_only_while_something_runs,
    a_payload_that_does_not_know_the_firmware_is_asked_about,
    an_account_activator_is_asked_about,
    cheats_go_to_the_enabler_found_when_the_type_is_not_known,
    cheats_follow_the_enabler_while_the_dialog_is_open,
    cheats_nexhen_has_elsewhere_are_listed_and_deleted,
    cheats_with_the_folders_of_nexhen_and_onionhen,
    etahen_cheats_as_before,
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
