#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""An install on a PS5 whose nexHEN is off: the app asks before it sends nexHEN, sends it once, and the install goes on.

run_nexhen.py --gui <orbislink-gui> --mock <mock_console.py>
"""

from __future__ import annotations

import argparse
import functools
import json
import os
import queue
import socket
import struct
import subprocess
import sys
import threading
import time
import traceback

from run_enablers import ELF, NEW, OVER, Console, free_port, loader_at, payload_up_to, release

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "tools", "mock-console"))
from make_test_pkg import build_pkg  # noqa: E402

NEXHEN = ELF + b"nexHEN"
ASKED = "payloads.nexHenQuestion.address || ''"
JOBS = "app.queue.rows.map(function (row) { return [row.titleId, row.state] })"
HELP = OVER + ".filter(function(item) { return item.text === 'Open Payloads' && item.clicked && item.visible }).length > 0"
BUTTON = OVER + ".filter(function(item) { return item.text === '%s' && item.clicked && item.visible })[0]"
BUTTONS = OVER + ".filter(function(item) { return item.text && item.clicked && item.visible }).slice(-12).map(function(item) { return item.text })"
CLOSE = "!!(" + BUTTON % "Close" + ")"
SEND = "!!(" + BUTTON % "Send nexHEN" + ")"
PS4 = "(app.addConsole('Fourth', '127.0.0.4', 'ps4'), app.selectConsole('%s'), 0)"


class Mute:
    """A port that takes connections and says nothing, as rest mode can leave one."""

    def __init__(self, host: str, port: int) -> None:
        self.server, self.taken = socket.create_server((host, port), backlog=50), []
        threading.Thread(target=lambda: [self.taken.append(self.server.accept()[0]) for _ in iter(int, 1)], daemon=True).start()


def package(console: Console, title: str = "CUSA00001") -> str:
    path = os.path.join(console.folder.name, title + ".pkg")
    with open(path, "wb") as out:
        out.write(build_pkg(f"UP0000-{title}_00-GAME000000000000", "Game", "gd", "01.00", 2000))
    return path


def nexhen_on_this_pc(console: Console, more: bytes = b"") -> str:
    """Sent from there once before, as the page's own button does; to a port nobody listens on, so that it has not just gone."""
    path = os.path.join(console.folder.name, "nexHEN-PS5_v1.50.elf")
    with open(path, "wb") as out:
        out.write(NEXHEN + more)
    console.job(f"payloads.sendFromPc({json.dumps('file://' + path)}, 1)", "payloads")
    return path


def install(console: Console, path: str) -> None:
    console.ask(f"(app.addPaths([{json.dumps(path)}], 0), 0)")


def press(console: Console, name: str) -> None:
    try:
        console.until("!!(" + BUTTON % name + ")", bool)
    except AssertionError:
        raise AssertionError(f"no button {name!r}; asked about, buttons on screen, jobs, said: {console.ask(f'[{ASKED}, {BUTTONS}, {JOBS}]')} "
                             f"{[entry['said'] for entry in console.said[-4:]]}") from None
    console.ask("(" + BUTTON % name + ".clicked(), 0)")


def done(rows: list) -> bool:
    return bool(rows) and all(state == "completed" for _, state in rows)


def asked_sent_once_and_the_install_goes_on(start) -> None:
    loader = loader_at("127.0.0.1")
    with start({}, on=False, api=9090, firmware=0x1442) as console:
        path = nexhen_on_this_pc(console)
        loader.taken.clear()
        install(console, package(console))
        console.until(ASKED, lambda address: address == "127.0.0.1")
        text = console.ask("payloads.nexHenQuestion.text")
        assert path in text and "kstuff-14xx.elf" in text, text
        assert not console.ask(HELP)
        # Not now: nothing goes, the install stays in the queue and nobody is asked again by itself.
        press(console, "Not now")
        console.until(ASKED, lambda address: address == "")
        time.sleep(8)
        assert console.ask(ASKED) == "" and not loader.taken
        assert [row[0] for row in console.ask(JOBS)] == ["CUSA00001"] and not done(console.ask(JOBS))
        # The queue's own button asks again.
        console.ask("(window.showInstallerHelp(), 0)")
        press(console, "Send nexHEN")
        console.until("payloads.busy", lambda busy: not busy and len(loader.taken) > 0)
        time.sleep(1)  # a while to start
        console.turn_on("--nexhen")
        console.until(JOBS, done)
        assert loader.taken == [NEXHEN] and console.ask(ASKED) == "", len(loader.taken)


def it_comes_by_itself(start) -> None:
    loader = loader_at("127.0.0.1")
    with start({}, on=False, api=9090, firmware=0x1360) as console:
        nexhen_on_this_pc(console)
        loader.taken.clear()
        install(console, package(console))
        console.until(ASKED, bool)
        assert "kstuff" not in console.ask("payloads.nexHenQuestion.text")
        console.turn_on("--nexhen")
        console.until(ASKED, lambda address: address == "")
        console.until("!!(" + BUTTON % "Send nexHEN" + ")", lambda there: not there)
        console.until(JOBS, done)
        # And asked for by hand on the Payloads page while it runs, that is said first.
        console.job(f"payloads.sendFromPc({json.dumps(os.path.join(console.folder.name, 'nexHEN-PS5_v1.50.elf'))}, 0)", "payloads")
        console.until("!!(" + BUTTON % "Send anyway" + ")", bool)
        assert not loader.taken


def from_its_author(start) -> None:
    loader = loader_at("127.0.0.1")
    with start({}, on=False, api=9090, firmware=0x1442) as console:
        kept = os.path.join(console.folder.name, "cache", "OrbisLink", "OrbisLink", "payloads")
        with open(os.path.join(kept, "releases.json"), "w", encoding="utf-8") as out:
            json.dump(release("ItsJokerZz/nexHEN", "v1.50", "nexHEN-PS4.elf", "nexHEN-PS5.elf"), out)
        with open(os.path.join(kept, "files", "nexHEN_v1.50.elf"), "wb") as out:
            out.write(NEW)  # downloaded before
        loader.taken.clear()
        install(console, package(console))
        text = (console.until(ASKED, bool), console.ask("payloads.nexHenQuestion.text"))[1]
        assert "GitHub (1.50" in text and "GPL-3.0" in text, text
        press(console, "Send nexHEN")
        console.until("payloads.busy", lambda busy: not busy and len(loader.taken) > 0)
        assert loader.taken == [NEW]


def from_the_console(start) -> None:
    """A copy there, whose FTP is another payload's."""
    loader = loader_at("127.0.0.1")
    with start({"ps5_autoloader/nexHEN-PS5.elf": NEXHEN, "nexHEN/config.ini": b""}, api=9090) as console:
        console.until("app.ftpState", lambda state: state == "available")
        loader.taken.clear()
        install(console, package(console))
        console.until(ASKED, bool)
        assert "/data/ps5_autoloader/nexHEN-PS5.elf" in console.ask("payloads.nexHenQuestion.text")
        # The Payloads page reads the console's folders at that moment: it is sent after that, and not refused.
        console.until(SEND, bool)
        console.ask(f"(payloads.refresh(), {BUTTON % 'Send nexHEN'}.clicked(), 0)")
        console.until("payloads.busy", lambda busy: not busy and len(loader.taken) > 0)
        assert loader.taken == [NEXHEN]


def cut_half_way(start) -> None:
    """A loader that hangs up: said, nothing installed, and it can be asked for again."""
    server = socket.create_server(("127.0.0.5", 9021))

    def hang_up() -> None:
        while True:
            client = server.accept()[0]
            client.recv(1)  # one that only looks whether it answers sends nothing, and ends by itself
            client.setsockopt(socket.SOL_SOCKET, socket.SO_LINGER, struct.pack("ii", 1, 0))
            client.close()

    threading.Thread(target=hang_up, daemon=True).start()
    with start({}, on=False, api=9090) as console:
        nexhen_on_this_pc(console, bytes(20_000_000))  # more than the network keeps on the way
        console.ask("(app.addConsole('Fifth', '127.0.0.5', 'ps5'), app.selectConsole('127.0.0.5'), app.applySettings({ installerPort: 9090 }), 0)")
        install(console, package(console))
        console.until(ASKED, lambda address: address == "127.0.0.5")
        console.said.clear()
        press(console, "Send nexHEN")
        console.until("payloads.busy", lambda busy: not busy and any(entry["error"] for entry in console.said))
        assert not done(console.ask(JOBS))
        console.ask("(window.showInstallerHelp(), 0)")
        console.until(ASKED, lambda address: address == "127.0.0.5")


def not_where_it_cannot_go(start) -> None:
    loader = loader_at("127.0.0.1")
    # No ELF loader: what to do is said, and the install waits all the same.
    with start({}, on=False, api=9090) as console:
        nexhen_on_this_pc(console)
        console.ask("(app.addConsole('Third', '127.0.0.3', 'ps5'), app.selectConsole('127.0.0.3'), app.applySettings({ installerPort: 9090 }), 0)")
        install(console, package(console))
        console.until(HELP, bool)
        assert "9021) does not answer" in console.ask("app.installerHelpText")
        assert console.ask(ASKED) == "" and len(console.ask(JOBS)) == 1
    # Another enabler's, a PS4's, a PS5 that never had it, and no copy of it anywhere: as before.
    for files, flags in (({"OnionHEN/": b""}, {"api": 9090}), ({}, {"api": 9090, "kind": "ps4"}), ({}, {}), ({}, {"api": 9090})):
        with start(files, **flags) as console:
            console.until("app.ftpState", lambda state: state == "available")
            loader.taken.clear()
            install(console, package(console))
            console.until(OVER + ".filter(function(item) { return item.text === 'Close' && item.clicked && item.visible }).length", bool)
            time.sleep(3)
            assert console.ask(ASKED) == "" and not loader.taken, flags


def another_enabler_comes_up(start) -> None:
    """Nothing is left to ask; and sent by hand over it, that one is named first."""
    loader = loader_at("127.0.0.1")
    with start({}, on=False, api=9090, firmware=0x1360) as console:
        path = nexhen_on_this_pc(console)
        loader.taken.clear()
        install(console, package(console))
        console.until(ASKED, bool)
        console.turn_on("--no-api", "--ftp-greeting", "220 Welcome to etaHEN 2.5B FTP")
        console.until(ASKED, lambda address: address == "")
        console.until(CLOSE, bool)  # and that one's way to an installer is said
        assert "DPI v2" in console.ask("app.installerHelpText") and not console.ask(SEND)
        press(console, "Close")
        console.job(f"payloads.sendFromPc({json.dumps(path)}, 0)", "payloads")
        console.until("!!(" + BUTTON % "Send anyway" + ")", bool)
        assert console.ask(OVER + ".some(function(item) { return /etaHEN already runs/.test(item.text || '') })")
        assert not loader.taken


def a_console_that_takes_connections_and_says_nothing(start) -> None:
    with start({}, on=False, api=9090) as console:
        mute = [Mute("127.0.0.7", port) for port in (9021, 9090, 1337)]  # 1337: a PS5's FTP, unless it has its own
        console.ask("(app.addConsole('Seventh', '127.0.0.7', 'ps5'), app.selectConsole('127.0.0.7'), app.applySettings({ installerPort: 9090 }), 0)")
        install(console, package(console))
        console.until(CLOSE, bool, 30)
        # And closing the app does not wait for it.
        console.ask("(app.showInstallerHelp(), 0)")
        time.sleep(2)
        began = time.monotonic()
        console.app.stdin.close()
        console.app.wait(30)
        assert time.monotonic() - began < 6, time.monotonic() - began
        assert all(one.taken for one in mute)


def asked_again_where_the_console_went(start) -> None:
    """The console came back at another address, or was not in use when there was nothing to offer."""
    loader_at("127.0.0.1"), loader_at("127.0.0.2")
    with start({}, on=False, api=9090, firmware=0x1360) as console:
        nexhen_on_this_pc(console)
        install(console, package(console))
        console.until(ASKED, lambda address: address == "127.0.0.1")
        for old, new in (("127.0.0.1", "127.0.0.2"), ("127.0.0.2", "127.0.0.1")):
            console.ask(f"(app.updateConsole('{old}', 'Console', '{new}', 'ps5'), 0)")
            console.until(ASKED, lambda address: address == new, 15)
        press(console, "Not now")
        # A PS5 with no ELF loader, left for another at once: its help comes when it is chosen again.
        console.ask("(app.addConsole('Third', '127.0.0.3', 'ps5'), app.selectConsole('127.0.0.3'), app.applySettings({ installerPort: 9090 }), 0)")
        install(console, package(console, "CUSA00002"))
        console.ask(PS4 % "127.0.0.4")
        time.sleep(8)
        assert not console.ask(CLOSE)
        console.ask("(app.selectConsole('127.0.0.3'), 0)")
        console.until(CLOSE, bool, 15)


def one_window_at_a_time(start) -> None:
    loader_at("127.0.0.1")
    both = f"[{SEND}, {CLOSE}]"
    with start({}, on=False, api=9090, firmware=0x1360) as console:
        nexhen_on_this_pc(console)
        console.ask(PS4 % "127.0.0.1")
        # The question first, then the PS4's help.
        install(console, package(console))
        console.until(ASKED, bool)
        console.until(SEND, bool)
        console.ask("(app.selectConsole('127.0.0.4'), 0)")
        install(console, package(console, "CUSA00002"))
        for _ in range(24):
            assert console.ask(both) != [True, True]
            time.sleep(0.25)
        press(console, "Not now")
        console.until(both, lambda seen: seen == [False, True])
        # The help first, then the question.
        console.ask("(app.selectConsole('127.0.0.1'), app.showInstallerHelp(), 0)")
        console.until(ASKED, bool)
        for _ in range(8):
            assert console.ask(both) == [False, True]
            time.sleep(0.25)
        press(console, "Close")
        console.until(both, lambda seen: seen == [True, False])
        # The PS4's help waits behind the question, and its installer comes: there is nothing to say any more.
        console.ask("(app.selectConsole('127.0.0.4'), app.showInstallerHelp(), 0)")
        ps4 = subprocess.Popen([sys.executable, console.mock_script, "--print-ports", "--host", "127.0.0.4", "--ftp-port", str(console.ftp),
                                "--api-port", "12800", "--root", os.path.join(console.folder.name, "console")],
                               stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True)
        try:
            ps4.stdout.readline()
            console.until("app.canInstallDirectly", bool)
            assert console.ask(both) == [True, False]
            press(console, "Not now")
            time.sleep(2)
            assert console.ask(both) == [False, False]
        finally:
            ps4.kill()


def the_sending_asks_and_is_told_no(start) -> None:
    """A nexHEN older than the console: that question has the screen alone, and what did not go is not said to have gone."""
    loader = loader_at("127.0.0.1"), loader_at("127.0.0.2")
    anyway = "!!(" + BUTTON % "Send anyway" + ")"
    loader[0].taken.clear(), loader[1].taken.clear()
    with start({}, on=False, api=9090, firmware=0x1360) as console:
        path = os.path.join(console.folder.name, "nexHEN-PS5_v1.50.elf")
        with open(path, "wb") as out:
            out.write(payload_up_to(0x0900))
        console.job(f"payloads.sendFromPc({json.dumps('file://' + path)}, 0)", "payloads")
        press(console, "Cancel")
        install(console, package(console))
        console.until(ASKED, lambda address: address == "127.0.0.1")
        # Another PS5 waits for its turn.
        console.ask("(app.addConsole('Other', '127.0.0.2', 'ps5'), app.selectConsole('127.0.0.2'), app.applySettings({ installerPort: 9090 }), 0)")
        install(console, package(console, "CUSA00002"))
        time.sleep(4)
        press(console, "Send nexHEN")
        console.until(anyway, bool)
        for _ in range(24):
            assert console.ask(f"[{anyway}, {SEND}]") == [True, False]
            time.sleep(0.25)
        press(console, "Cancel")
        console.until(f"[{anyway}, {SEND}]", lambda seen: seen == [False, True])
        assert console.ask(ASKED) == "127.0.0.2"
        press(console, "Not now")
        console.ask("(app.selectConsole('127.0.0.1'), window.showInstallerHelp(), 0)")
        console.until(ASKED, lambda address: address == "127.0.0.1")
        assert not loader[0].taken and not loader[1].taken


def only_where_nexhen_is_known_to_go(start) -> None:
    """A second PS5, never seen with it, and a file that is not a payload any more."""
    loader, other = loader_at("127.0.0.1"), loader_at("127.0.0.2")
    with start({}, on=False, api=9090, firmware=0x1360) as console:
        path = nexhen_on_this_pc(console)
        loader.taken.clear(), other.taken.clear()
        console.ask("(app.addConsole('Other', '127.0.0.2', 'ps5'), app.selectConsole('127.0.0.2'), app.applySettings({ installerPort: 12800 }), 0)")
        install(console, package(console))
        console.until(CLOSE, bool)
        assert console.ask(ASKED) == ""
        press(console, "Close")
        with open(path, "wb") as out:
            out.write(b"a shopping list")
        console.ask("(app.selectConsole('127.0.0.1'), app.applySettings({ installerPort: 9090 }), 0)")
        install(console, package(console, "CUSA00002"))
        console.until(CLOSE, bool)
        assert console.ask(ASKED) == "" and not loader.taken and not other.taken


def from_an_author_that_is_slow_or_has_a_newer_one(start) -> None:
    loader = loader_at("127.0.0.1")
    with start({}, on=False, api=9090, firmware=0x1442) as console:
        kept = os.path.join(console.folder.name, "cache", "OrbisLink", "OrbisLink", "payloads")

        def has(tag: str, at: int) -> None:
            answers = release("ItsJokerZz/nexHEN", tag, "nexHEN-PS4.elf", "nexHEN-PS5.elf")
            for answer in answers.values():
                answer["at"] = at or answer["at"]
            with open(os.path.join(kept, "releases.json"), "w", encoding="utf-8") as out:
                json.dump(answers, out)
            with open(os.path.join(kept, "files", f"nexHEN_{tag}.elf"), "wb") as out:
                out.write(NEW)

        has("v1.50", 0)
        loader.taken.clear()
        install(console, package(console))
        console.until(ASKED, bool)
        console.until("payloads.catalogLoading", lambda loading: not loading)
        has("v1.60", int(time.time()))
        console.ask("(payloads.refreshCatalog(), 0)")
        console.until("payloads.catalog.filter(function(entry) { return entry.name === 'nexHEN' })[0].version", lambda version: version == "1.60")
        press(console, "Send nexHEN")
        text = console.until("payloads.nexHenQuestion.text || ''", lambda text: "GitHub (1.60" in text)
        assert not loader.taken and "kstuff" not in text, text
        press(console, "Send nexHEN")
        console.until("payloads.busy", lambda busy: not busy and len(loader.taken) > 0)
        # It may be starting still: not offered again at once.
        console.said.clear()
        console.ask("(window.showInstallerHelp(), 0)")
        time.sleep(3)
        assert console.ask(ASKED) == "" and any("a moment ago" in entry["said"] for entry in console.said), console.said
        assert loader.taken == [NEW]
        # It did not: asked by itself, half a minute after it went.
        console.until(ASKED, bool)
    # Nothing anywhere, and an internet that takes connections and says nothing.
    silent = free_port()
    Mute("127.0.0.1", silent)
    with start({}, on=False, api=9090, firmware=0x1442, internet=silent) as console:
        install(console, package(console))
        console.until(CLOSE, bool, 20)
        assert console.ask(ASKED) == ""


def one_question_for_each_console(start) -> None:
    here, other = loader_at("127.0.0.1"), loader_at("127.0.0.2")
    with start({}, on=False, api=9090) as console:
        nexhen_on_this_pc(console)
        console.ask("(app.addConsole('Other', '127.0.0.2', 'ps5'), app.selectConsole('127.0.0.2'), app.applySettings({ installerPort: 9090 }), 0)")
        here.taken.clear(), other.taken.clear()
        install(console, package(console))
        install(console, package(console, "CUSA00002"))
        console.until(ASKED, lambda address: address == "127.0.0.2")
        # The other console is used meanwhile: its question comes after this one's answer.
        console.ask("(app.selectConsole('127.0.0.1'), 0)")
        install(console, package(console, "CUSA00003"))
        time.sleep(4)
        assert console.ask(ASKED) == "127.0.0.2"
        press(console, "Send nexHEN")
        console.until("payloads.busy", lambda busy: not busy and len(other.taken) > 0)
        console.until(ASKED, lambda address: address == "127.0.0.1")
        press(console, "Not now")
        time.sleep(4)
        assert console.ask(ASKED) == "" and other.taken == [NEXHEN] and not here.taken


def never_over_another_enabler(start) -> None:
    """What only enablers leave answering is enough: no question, and sent by hand it is said first."""
    loader, silent = loader_at("127.0.0.1"), {address: loader_at(address) for address in ("127.0.0.6", "127.0.0.8", "127.0.0.10")}
    Mute("127.0.0.6", 1337)  # its FTP, busy with somebody else
    Mute("127.0.0.10", 2121)  # the same, on a port that was changed
    Mute("127.0.0.8", 9090)  # as etaHEN's DPI v1, which waits for its JSON
    # By a greeting on a port that is not the set one; by OnionHEN's port, with two folders in /data; by a port alone.
    for greeting in ("220 Welcome to etaHEN 2.5B FTP", "220 Service is ready", *silent):
        with start({"OnionHEN/": b"", "nexHEN/": b""}, on=False, api=9090, firmware=0x1360) as console:
            path = nexhen_on_this_pc(console)
            loader.taken.clear()
            if greeting not in silent:
                console.ftp = 1337
                console.turn_on("--no-api", "--ftp-greeting", greeting)
            else:
                console.ask(f"(app.addConsole('Other', '{greeting}', 'ps5'), app.selectConsole('{greeting}'), app.applySettings({{ installerPort: 9090 }}), 0)")
            install(console, package(console))
            console.until(CLOSE, bool, 30)
            assert console.ask(ASKED) == "", greeting
            press(console, "Close")
            console.job(f"payloads.sendFromPc({json.dumps(path)}, 0)", "payloads")
            console.until("!!(" + BUTTON % "Send anyway" + ")", bool)
            named = console.ask(OVER + ".some(function(item) { return /etaHEN already runs/.test(item.text || '') })")
            assert named == ("etaHEN" in greeting) and not loader.taken and not any(one.taken for one in silent.values()), greeting


def a_ps4_that_has_its_address_by_then_is_asked_nothing(start) -> None:
    """Its 9090 is GoldHEN's payload loader, and its FTP is off: only the host-id says who it is."""
    at, loader, queue_port = "127.0.0.11", loader_at("127.0.0.11"), Mute("127.0.0.11", 9090)
    with start({}, on=False, api=9090, firmware=0x1360) as console:
        def answers(host_id: str) -> None:
            with open(os.path.join(console.folder.name, "config", "orbislink", "who-answers.json"), "w", encoding="utf-8") as out:
                json.dump({at: host_id}, out)
            time.sleep(6)  # who answers is asked every five seconds
            queue_port.taken.clear(), loader.taken.clear(), console.said.clear()

        path = nexhen_on_this_pc(console)
        answers("02005E10000A")
        console.ask(f"(app.addConsole('Eleventh', '{at}', 'ps5'), app.selectConsole('{at}'),"
                    f" app.rememberConsoleType('{at}', true, '02005E10000A'), app.applySettings({{ installerPort: 9090 }}), 0)")
        another = "Another console answers at this address now"
        # Sent by hand.
        answers("02005E10000B")
        said = console.job(f"payloads.sendFromPc({json.dumps(path)}, 0)", "payloads")
        assert another in said and not loader.taken and not queue_port.taken, (said, len(queue_port.taken))
        # An install that waits: no question, and why.
        console.ask("(app.showInstallerHelp(), 0)")
        console.until("0", lambda _: any(another in entry["said"] for entry in console.said), 15)
        assert console.ask(ASKED) == "" and not loader.taken and not queue_port.taken, len(queue_port.taken)


def right_after_another_enabler_was_sent(start) -> None:
    loader = loader_at("127.0.0.1")
    with start({}, on=False, api=9090, firmware=0x1360) as console:
        nexhen_on_this_pc(console)
        loader.taken.clear()
        path = os.path.join(console.folder.name, "etaHEN_2.5B.elf")
        with open(path, "wb") as out:
            out.write(NEW)
        console.said.clear()
        console.ask(f"(payloads.sendFromPc({json.dumps(path)}, 0), 0)")
        install(console, package(console))
        console.until("payloads.busy", lambda busy: not busy and len(loader.taken) > 0)
        time.sleep(8)
        assert console.ask(ASKED) == "" and loader.taken == [NEW], loader.taken
        assert any("etaHEN_2.5B.elf was sent" in entry["said"] for entry in console.said), console.said
    # It goes while the question about nexHEN is there, behind its own.
    with start({}, on=False, api=9090, firmware=0x1360) as console:
        nexhen_on_this_pc(console)
        loader.taken.clear()
        path = os.path.join(console.folder.name, "etaHEN_2.5B.elf")
        with open(path, "wb") as out:
            out.write(payload_up_to(0x0900))
        console.job(f"payloads.sendFromPc({json.dumps(path)}, 0)", "payloads")
        install(console, package(console))
        console.until(ASKED, bool)
        press(console, "Send anyway")
        console.until("payloads.busy", lambda busy: not busy and len(loader.taken) > 0)
        press(console, "Send nexHEN")
        time.sleep(5)
        assert console.ask(ASKED) == "" and len(loader.taken) == 1, len(loader.taken)


def another_enabler_while_the_sending_asks(start) -> None:
    """Who agreed to send a nexHEN that is too old for the firmware is told of what started since, and decides again."""
    loader = loader_at("127.0.0.1")
    with start({}, on=False, api=9090, firmware=0x1360) as console:
        loader.taken.clear()
        path = os.path.join(console.folder.name, "nexHEN-PS5_v1.50.elf")
        with open(path, "wb") as out:
            out.write(payload_up_to(0x0900))
        console.job(f"payloads.sendFromPc({json.dumps(path)}, 0)", "payloads")
        console.ftp = 1337
        console.turn_on("--no-api", "--ftp-greeting", "220 Welcome to etaHEN 2.5B FTP")
        press(console, "Send anyway")
        said = OVER + ".some(function(item) { return item.visible && /etaHEN already runs/.test(item.text || '') })"
        console.until(said, bool)
        assert not loader.taken
        press(console, "Send anyway")
        console.until("payloads.busy", lambda busy: not busy and len(loader.taken) > 0)
        time.sleep(2)
        assert not console.ask(said) and len(loader.taken) == 1


def a_copy_on_another_port_is_not_offered(start) -> None:
    """The console's files are read on the set port: a copy seen on another could not be sent."""
    loader = loader_at("127.0.0.1")
    with start({"ps5_autoloader/nexHEN-PS5.elf": NEW}, on=False, api=9090, firmware=0x1360) as console:
        nexhen_on_this_pc(console)
        loader.taken.clear()
        console.ftp = 2121
        console.turn_on("--no-api")
        install(console, package(console))
        console.until(ASKED, bool)
        press(console, "Send nexHEN")
        console.until("payloads.busy", lambda busy: not busy and len(loader.taken) > 0)
        assert loader.taken in ([NEXHEN], [NEW]), loader.taken  # NEW: the app had found the port by itself meanwhile


def a_loader_that_answers_again(start) -> None:
    """And nothing is said of it any more."""
    with start({}, on=False, api=9090) as console:
        nexhen_on_this_pc(console)
        console.ask("(app.addConsole('Ninth', '127.0.0.9', 'ps5'), app.selectConsole('127.0.0.9'), app.applySettings({ installerPort: 9090 }), 0)")
        install(console, package(console))
        console.until(HELP, bool)
        assert "9021) does not answer" in console.ask("app.installerWays")
        press(console, "Close")
        loader_at("127.0.0.9")
        console.ask("(window.showInstallerHelp(), 0)")
        press(console, "Not now")
        assert "9021) does not answer" not in console.ask("app.installerWays")


TESTS = [asked_sent_once_and_the_install_goes_on, it_comes_by_itself, from_its_author, from_the_console, cut_half_way,
         not_where_it_cannot_go, one_question_for_each_console, another_enabler_comes_up,
         a_console_that_takes_connections_and_says_nothing, asked_again_where_the_console_went, one_window_at_a_time,
         only_where_nexhen_is_known_to_go, from_an_author_that_is_slow_or_has_a_newer_one,
         the_sending_asks_and_is_told_no, never_over_another_enabler, a_ps4_that_has_its_address_by_then_is_asked_nothing,
         right_after_another_enabler_was_sent, another_enabler_while_the_sending_asks, a_copy_on_another_port_is_not_offered, a_loader_that_answers_again]


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--gui", required=True)
    parser.add_argument("--mock", required=True)
    parser.add_argument("--without-authors", action="store_true", help="a build that downloads nothing from the authors' releases")
    parser.add_argument("names", nargs="*", help="only these")
    arguments = parser.parse_args()
    arguments.cheats = "http://127.0.0.1:1/"
    failed = 0
    for test in TESTS:
        if arguments.names and test.__name__ not in arguments.names:
            continue
        if arguments.without_authors and test in (from_its_author, from_an_author_that_is_slow_or_has_a_newer_one):
            continue
        began = time.monotonic()
        try:
            test(functools.partial(Console, arguments))
            print(f"[ok]   {test.__name__} ({time.monotonic() - began:.0f} s)", flush=True)
        except (AssertionError, queue.Empty) as wrong:
            failed += 1
            line = traceback.extract_tb(wrong.__traceback__)[1].line
            print(f"[FAIL] {test.__name__}: {type(wrong).__name__} {wrong} in: {line}", flush=True)
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
