#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""The library by game: each game of this PC once, with what of it the console has, against the fake console.

What the window shows of each (orbislink-gui --selftest-ask) has to agree with itself, with the console's disk and
with the queue, before and after its buttons are used.
"""

from __future__ import annotations

import argparse
import contextlib
import functools
import importlib.util
import json
import os
import shutil
import struct
import subprocess
import sys
import time

from run_enablers import ITEMS, Console, Cut
from run_integration import child_env, free_port

FOLDER = "My games"
# The shelf's cards, by title ID, and what the details show, as a person reads it.
CARDS = ("(function () { var out = {}; for (var i = 0; i < shelf.count; ++i) { var card = shelf.card(i);"
         " if (card.card === 'title') { if (!out[card.titleId]) out[card.titleId] = []; out[card.titleId].push(card) } } return out })()")
VIEW = ITEMS + ".filter(function (item) { return item.chosenKey !== undefined && item.selectKey !== undefined })[0]"
PANEL = ITEMS + ".filter(function (item) { return item.pieces !== undefined && item.byHand !== undefined })[0]"
QUEUE = "app.queue.rows.map(function (row) { return [row.titleId, row.kind, row.version, row.label, row.state, row.console] })"


def package(maker, title_id: str, title: str, category: str, version: str, size: int, label: str = "GAME000000000000") -> bytes:
    return maker.build_pkg(f"UP0000-{title_id}_00-{label}", title, category, version, size)


def disc(boot: bytes) -> bytes:
    """The image of a disc that starts that program (as tests/disc_image.h makes them)."""
    def record(extent: int, size: int, name: bytes) -> bytes:
        return struct.pack("<BxI4xI4x14xB", 34 + len(name) // 2 * 2, extent, size, len(name)) + name

    image = bytearray(20 * 2048)
    for at, content in ((16 * 2048, b"\1CD001\1"), (16 * 2048 + 156, record(18, 2048, b"\0")),
                        (18 * 2048, record(19, len(boot), b"SYSTEM.CNF;1")), (19 * 2048, boot)):
        image[at:at + len(content)] = content
    return bytes(image)


def disks(maker) -> tuple[dict[str, bytes], dict[str, bytes]]:
    """What this PC has and what the console has."""
    make = functools.partial(package, maker)
    pc = {
        # All to install, with an older update that the newer one brings.
        "vulcan-1.00.pkg": make("CUSA00001", "Vulcan Run", "gd", "01.00", 90000),
        "vulcan-1.12.pkg": make("CUSA00001", "Vulcan Run", "gp", "01.12", 40000),
        "vulcan-1.05.pkg": make("CUSA00001", "Vulcan Run", "gp", "01.05", 30000),
        "vulcan-track.pkg": make("CUSA00001", "Mountain Track", "ac", "01.00", 20000, "MOUNTAINTRACK000"),
        "vulcan-cars.pkg": make("CUSA00001", "Classic Cars", "ac", "01.00", 10000, "CLASSICCARS00000"),
        # The console has the game at 1.03 and one of the two add-ons.
        "sea-1.07.pkg": make("CUSA00002", "Sea of Wind", "gp", "01.07", 34000),
        "sea-island.pkg": make("CUSA00002", "Lost Island", "ac", "01.00", 21000, "LOSTISLAND000000"),
        "sea-suits.pkg": make("CUSA00002", "Sailor Suits", "ac", "01.00", 9000, "SAILORSUITS00000"),
        # All of it is there.
        "tower-1.00.pkg": make("CUSA00003", "Valley Tower", "gd", "01.00", 80000),
        "tower-1.02.pkg": make("CUSA00003", "Valley Tower", "gp", "01.02", 11000),
        # Of a game that is nowhere.
        "night-2.10.pkg": make("CUSA00004", "City Night", "gp", "02.10", 52000),
        "night-new.pkg": make("CUSA00004", "New District", "ac", "01.00", 19000, "NEWDISTRICT00000"),
        # The same game twice.
        "blocks.pkg": make("CUSA00005", "Blocks and More", "gd", "01.00", 47000),
        "blocks (1).pkg": make("CUSA00005", "Blocks and More", "gd", "01.00", 47000),
    }
    console = {
        "app/CUSA00002/app.pkg": make("CUSA00002", "Sea of Wind", "gd", "01.00", 60000),
        "patch/CUSA00002/patch.pkg": make("CUSA00002", "Sea of Wind", "gp", "01.03", 15000),
        "addcont/CUSA00002/SAILORSUITS00000/ac.pkg": pc["sea-suits.pkg"],
        "app/CUSA00003/app.pkg": pc["tower-1.00.pkg"],
        "patch/CUSA00003/patch.pkg": pc["tower-1.02.pkg"],
        # Only the console has it.
        "app/CUSA00006/app.pkg": make("CUSA00006", "Golden Goal", "gd", "01.00", 70000),
    }
    # What the console's own list says of each: its version is the update's once there is one.
    for title_id, title, version in (("CUSA00002", "Sea of Wind", "01.03"), ("CUSA00003", "Valley Tower", "01.02"),
                                     ("CUSA00006", "Golden Goal", "01.00")):
        console[f"../system_data/priv/appmeta/{title_id}/param.sfo"] = maker.build_sfo(
            {"APP_VER": version, "CATEGORY": "gd", "TITLE": title, "TITLE_ID": title_id, "VERSION": "01.00"})
    return pc, console


def coherent(card: dict) -> None:
    """What one card says does not contradict itself."""
    pieces, state, name = card["pieces"], card["state"], card["key"]
    chosen = [piece for piece in pieces if piece["chosen"]]
    assert card["lacks"] == len(chosen), (name, card["lacks"], chosen)
    assert all(not piece["why"] and piece["ids"] for piece in chosen), (name, chosen)
    assert sum(piece["kind"] == "game" for piece in chosen) <= 1, (name, chosen)
    installs = {"install", "installPending"} & set(card["actions"])
    may = [piece for piece in pieces if piece["ids"] and not piece["why"]]
    assert bool(installs) == bool(may), (name, installs, may)
    if state in ("complete", "there", "queued", "nogame"):
        assert not chosen, (name, state, chosen)
    if state in ("complete", "there"):
        assert all(piece["why"] in ("installed", "covered", "old") for piece in pieces), (name, pieces)
    if state in ("new", "missing"):
        assert chosen, (name, state)
    if state == "nogame":
        assert not any(piece["kind"] == "game" for piece in pieces) and not card["reach"], (name, pieces)
    if state == "new":
        assert not card["reach"] and not any(piece["why"] == "installed" for piece in pieces), (name, pieces)
    newest = [piece for piece in pieces if piece["kind"] == "update" and piece["ids"]]
    assert not any(piece["chosen"] for piece in newest[1:]), (name, newest)


class Library:
    def __init__(self, console: Console) -> None:
        self.console, self.ask, self.until = console, console.ask, console.until

    def open(self, place: str) -> None:
        self.ask("(shelf.home(), 0)")
        self.until("shelf.count > 0 && shelf.level === 'home'", bool)
        self.ask("(function () { for (var i = 0; i < shelf.count; ++i) if (shelf.card(i).id === '" + place + "')"
                 " { shelf.openCard(i); return 1 } return 0 })()")
        self.until("shelf.level !== 'home' && !shelf.loading && shelf.count > 0", bool)

    def cards(self, wanted=lambda cards: True) -> dict[str, dict]:
        """Each title's card, once the list says what is `wanted`: there is never more than one of the same game."""
        cards = self.until(CARDS, lambda now: all(len(these) == 1 for these in now.values()) and wanted(
            {title: these[0] for title, these in now.items()}))
        cards = {title: these[0] for title, these in cards.items()}
        for card in cards.values():
            coherent(card)
        return cards

    def panel(self, key: str) -> dict:
        """What the details show of one, as drawn."""
        assert self.ask(f"{VIEW}.selectKey('{key}')"), key
        time.sleep(0.3)
        return self.ask(f"(function (panel) {{ return {{ state: panel.stateTag.text, remark: (panel.remark || {{}}).text || '',"
                        " button: panel.button.visible ? panel.button.text : '', enabled: panel.button.enabled,"
                        " rows: panel.pieces.map(function (piece) { return [piece.kind, panel.says(piece), panel.wanted(piece)] }) } })"
                        f"({PANEL})")


@functools.cache
def relay_at(port: int) -> Cut:
    """The other console's FTP, on its port until the end of the run."""
    return Cut(port, 0, "127.0.0.2")


@contextlib.contextmanager
def second(arguments: argparse.Namespace, console: Console, game: bytes, *flags: str):
    """Another console, with one game, that takes a while to say so."""
    disk = os.path.join(console.folder.name, "other")
    os.makedirs(os.path.join(disk, "user", "app", "CUSA00005"), exist_ok=True)
    os.makedirs(os.path.join(disk, "user", "patch"), exist_ok=True)
    with open(os.path.join(disk, "user", "app", "CUSA00005", "app.pkg"), "wb") as out:
        out.write(game)
    behind = free_port()
    mock = subprocess.Popen([sys.executable, arguments.mock, "--print-ports", "--host", "127.0.0.2", "--ftp-port", str(behind),
                             "--api-port", str(console.api), "--root", disk, "--slow", "3", *(flags or ("--ftp-slow-folder", "app"))], stdout=subprocess.PIPE,
                            stderr=subprocess.DEVNULL, text=True, env=child_env())
    try:
        mock.stdout.readline()
        relay = relay_at(console.ftp)
        relay.behind = ("127.0.0.2", behind)
        yield relay
    finally:
        mock.kill()
        mock.wait()


def by_game(arguments: argparse.Namespace, start, pc: dict[str, bytes], installed: dict[str, bytes]) -> None:
    files = {os.path.join("..", "user", path): content for path, content in installed.items()}
    with start(files, "--slow", "3", kind="ps4", others={"Other": "127.0.0.2"}) as console:
        folder = os.path.join(console.folder.name, FOLDER)
        os.makedirs(folder)
        for name, content in pc.items():
            with open(os.path.join(folder, name), "wb") as out:
                out.write(content)
        library = Library(console)
        ask, until = console.ask, console.until
        until("app.ftpState", lambda state: state == "available")
        ask("(function () { window.view = 'games'; window.width = 1600; window.height = 1000; return 0 })()")
        ask(f"(shelf.addFolder({json.dumps('file://' + folder)}), 0)")
        place = until(f"(shelf.locations.filter(function (place) {{ return place.path === {json.dumps(folder)} }})[0] || {{}}).id || ''", bool)

        library.open(place)
        cards = library.cards(lambda now: now.get("CUSA00002", {}).get("state") == "missing")
        assert {title: card["state"] for title, card in cards.items()} == {
            "CUSA00001": "new", "CUSA00002": "missing", "CUSA00003": "complete", "CUSA00004": "nogame", "CUSA00005": "new"}, cards
        assert ask("shelf.count") == 5
        first = library.panel("game:CUSA00001")
        assert first["button"].startswith("Install all · ") and first["enabled"], first
        assert first["rows"] == [["game", "", True], ["update", "", True], ["update", "Not needed: 1.12 already brings it", False],
                                 ["addon", "", True], ["addon", "", True]], first
        # The game left out takes what needs it along; back in, all is as it was offered.
        toggle = f"(function (panel) {{ panel.toggle(panel.pieces[0]); return panel.chosen.length }})({PANEL})"
        assert ask(toggle) == 0 and not library.panel("game:CUSA00001")["enabled"]
        assert ask(toggle) == 4
        one = library.panel("game:CUSA00005")
        assert one["button"].startswith("Install · ") and len(one["rows"]) == 1, one
        none = library.panel("game:CUSA00004")
        assert not none["button"] and "Without it" in none["remark"], none
        whole = library.panel("game:CUSA00003")
        assert not whole["button"] and whole["state"] == "Complete" and "Console" in whole["remark"], whole
        sea = library.panel("game:CUSA00002")
        assert sea["state"] == "2 missing" and sea["button"].startswith("Install what is missing · "), sea
        assert sorted(sea["rows"]) == [["addon", "", True], ["addon", "Installed", False], ["game", "Installed", False],
                                       ["update", "The console has 1.03", True]], sea
        # A file is found by its name, though its game is the one listed.
        ask("(shelf.query = 'sea-island', 0)")
        until("shelf.count", lambda count: count == 1)
        assert ask("shelf.card(0).titleId") == "CUSA00002"
        ask("(shelf.query = '', 0)")
        until("shelf.count", lambda count: count == 5)

        # Its button: only what is missing, the update first, and nothing of it is offered again.
        library.panel("game:CUSA00002")
        ask(f"({PANEL}.button.clicked(), 0)")
        rows = until(QUEUE, lambda now: len(now) == 2)
        assert [row[:2] for row in rows] == [["CUSA00002", "update"], ["CUSA00002", "addon"]], rows
        cards = library.cards(lambda now: now["CUSA00002"]["state"] == "queued")
        assert "install" not in cards["CUSA00002"]["actions"]
        paths = [os.path.join(folder, name) for name in ("sea-1.07.pkg", "sea-island.pkg")]
        ask(f"(shelf.installPieces('game:CUSA00002', {json.dumps(paths)}), 0)")
        time.sleep(0.5)
        assert len(ask(QUEUE)) == 2, ask(QUEUE)
        # One given up: its game says again that it is missing.
        ask("(app.cancelTask(app.queue.rows[1].taskId), 0)")
        library.cards(lambda now: now["CUSA00002"]["state"] == "missing")

        # A game's file that went since the list was made: its add-ons do not go without it.
        console.said.clear()
        os.rename(os.path.join(folder, "vulcan-1.00.pkg"), os.path.join(folder, "vulcan.away"))
        ask("(shelf.act('game:CUSA00001', 'install'), 0)")
        assert not [row for row in ask(QUEUE) if row[0] == "CUSA00001"], ask(QUEUE)
        assert any("The list changed meanwhile" in entry["said"] for entry in console.said), console.said
        os.rename(os.path.join(folder, "vulcan.away"), os.path.join(folder, "vulcan-1.00.pkg"))
        ask("(shelf.refresh(), 0)")
        library.cards(lambda now: now.get("CUSA00001", {}).get("lacks") == 4 and len(now) == 5)

        # Asked for as the page is left, and over with nobody looking: back on it, it is not offered again.
        until("app.queue.rows.filter(function (row) { return row.active }).length", lambda active: active == 0)
        ask("(shelf.act('game:CUSA00005', 'install'), window.view = 'queue', 0)")
        until(QUEUE, lambda now: any(row[0] == "CUSA00005" and row[4] == "completed" for row in now))
        ask("(function () { window.view = 'games'; return 0 })()")
        for _ in range(10):
            assert ask(CARDS)["CUSA00005"][0]["state"] in ("queued", "complete"), ask(CARDS)["CUSA00005"]
            time.sleep(0.1)

        # Whole on this one, wanted on another: that one is read first, and the one in use stays. Twice is once.
        other = ask("app.consoles[1].id")
        there = f"{QUEUE}.filter(function (row) {{ return row[5] === 'Other' }})"
        send = f"(shelf.installOn('game:CUSA00003', ['{other}']), 0)"
        ask(send)  # it is off
        until("1", lambda _: any("Nothing was sent to Other: it does not answer" in entry["said"] for entry in console.said))
        assert ask(there) == []
        with second(arguments, console, pc["blocks.pkg"]) as its_ftp:
            ask(send)
            rows = until(there, lambda now: len(now) == 2)
            assert [row[1] for row in rows] == ["game", "update"], rows
            console.said.clear()
            ask(send)
            until("1", lambda _: any(entry["said"].startswith("Nothing was sent to Other") for entry in console.said))
            assert len(ask(there)) == 2 and ask("app.consoleAddress") == "127.0.0.1"

            # Several at once: each says what it would get, and a package on its way to both is given up on both.
            ask("(shelf.readConsoles('game:CUSA00001'), 0)")
            choices = until("shelf.consoleChoices", lambda now: not any(one["reading"] for one in now))
            assert [(one["inUse"], one["can"]) for one in choices] == [(True, True), (False, True)], choices
            assert all("to send" in one["says"] for one in choices), choices
            both = json.dumps([one["id"] for one in choices])
            rows = "app.queue.rows.filter(function (row) { return row.titleId === 'CUSA00001' && row.state === '%s' })"
            ask(f"(app.pauseQueue(), shelf.installOn('game:CUSA00001', {both}), 0)")
            waiting = until(rows % "pending", lambda now: len({row["console"] for row in now}) == 2)
            first = next(row for row in waiting if row["category"] == "DLC")  # a game takes what goes with it along
            names = ask(f"app.alsoGoingTo('{first['taskId']}')")
            assert len(names) == 1 and names != [first["console"]], (names, first)
            ask(f"(app.cancelEverywhere('{first['taskId']}'), 0)")
            gone = until(rows % "cancelled", lambda now: len(now) == 2)
            assert gone[0]["title"] == gone[1]["title"] and gone[0]["console"] != gone[1]["console"], gone
            assert len(ask(rows % "pending")) == len(waiting) - 2
            ask(f"({rows % 'pending'}.map(function (row) {{ return row.taskId }}).forEach(function (id) {{ app.cancelTask(id) }}), 0)")
            until(rows % "cancelled", lambda now: len(now) == len(waiting))
            ask(f"({rows % 'cancelled'}.map(function (row) {{ return row.taskId }}).forEach(function (id) {{ app.removeTask(id) }}), app.resumeQueue(), 0)")
            library.cards(lambda now: now["CUSA00001"]["lacks"] == 4)

            # What the other has was read and shown: when it cannot be read again, all of it is not sent once more.
            ask("(shelf.readConsoles('game:CUSA00003'), 0)")
            until("shelf.consoleChoices", lambda now: not any(one["reading"] for one in now))
            before = len(ask(there))
            its_ftp.until = time.monotonic() + 3600
            console.said.clear()
            ask(send)
            until("1", lambda _: any("could not be read this time" in entry["said"] for entry in console.said))
            assert len(ask(there)) == before
            its_ftp.until = 0

            # Right after the console is changed: what it has is read before anything goes to it, and the page says so.
            key = "game:CUSA00001"
            library.panel(key)
            ask(f"({PANEL}.toggle({PANEL}.pieces[3]), 0)")
            assert ask(f"{PANEL}.chosen.length") == 3
            ask("(app.selectConsole('127.0.0.2'), 0)")
            until("app.ftpState", lambda state: state == "available")
            assert ask("shelf.readingConsole")
            reading = library.panel(key)
            assert not reading["enabled"] and reading["remark"] == "Reading what Other has…", reading
            assert ask(f"{PANEL}.chosen.length") == 4, "what was left out of one console is left out of another"
            console.said.clear()
            ask("(shelf.act('game:CUSA00005', 'install'), 0)")
            until("1", lambda _: any("still being read" in entry["said"] for entry in console.said))
            assert not ask(f"{there}.filter(function (row) {{ return row[0] === 'CUSA00005' }})")
            library.cards(lambda now: now["CUSA00005"]["state"] == "complete")
            assert library.panel(key)["enabled"] and not ask("shelf.readingConsole")

            # Only copied there, and over while it is read for the rest: the game is not installed by that, and it goes too.
            ask(f"(app.addPaths([{json.dumps(os.path.join(folder, 'vulcan-1.00.pkg'))}], 1),"
                f" shelf.installOn('{key}', ['{other}']), 0)")
            vulcan = f"{QUEUE}.filter(function (row) {{ return row[0] === 'CUSA00001' && row[5] === '' }})"  # the one in use has no name there
            rows = until(vulcan, lambda now: len(now) > 1)
            assert sorted(row[1] for row in rows) == ["addon", "addon", "game", "game", "update"], rows
            ask(f"({QUEUE.split('.map')[0]}.filter(function (row) {{ return row.titleId === 'CUSA00001' && !row.active }})"
                ".map(function (row) { return row.taskId }).forEach(function (id) { app.cancelTask(id) }), 0)")
            ask("(app.selectConsole('127.0.0.1'), 0)")
            until("app.ftpState", lambda state: state == "available")
            library.cards(lambda now: now["CUSA00002"]["state"] == "missing")

            # In a place of the console in use, what was chosen is let go of when another is used: it is not that one's.
            library.open("console-installed")
            library.cards(lambda now: len(now) == 3)
            assert ask(f"{VIEW}.selectKey('installed:CUSA00006')") and ask(f"{VIEW}.chosenKey") == "installed:CUSA00006"
            ask("(app.selectConsole('127.0.0.2'), 0)")
            until(f"{VIEW}.chosenKey", lambda key: key == "")
            ask("(app.selectConsole('127.0.0.1'), 0)")
            until("app.ftpState", lambda state: state == "available")

        # One that lists some of it only: read again or not, its buttons come back.
        many = os.path.join(console.folder.name, "Many")
        os.mkdir(many)
        for number in range(6000): # a while to look through
            os.link(os.path.join(folder, "sea-suits.pkg"), os.path.join(many, f"{number}.pkg"))
        ask(f"(shelf.addFolder({json.dumps('file://' + many)}), 0)")
        with second(arguments, console, pc["blocks.pkg"], "--ftp-broken-folder", "patch"):
            ask("(app.selectConsole('127.0.0.2'), 0)")
            until("shelf.readingConsole", bool)
            until("shelf.readingConsole", lambda reading: not reading)
            library.open("console-installed")
            until("shelf.readingConsole", lambda reading: not reading, seconds=10)
            ask("(app.selectConsole('127.0.0.1'), 0)")
            until("app.ftpState", lambda state: state == "available")
        shutil.rmtree(many)
        # One that takes the connection and lists nothing holds them for half a minute.
        hold = os.path.join(console.folder.name, "hold")
        open(hold, "w").close()
        with second(arguments, console, pc["blocks.pkg"], "--ftp-hold", hold):
            ask("(app.selectConsole('127.0.0.2'), 0)")
            until("shelf.readingConsole", bool)
            until("shelf.readingConsole", lambda reading: not reading, seconds=35)
            os.remove(hold)
            ask("(app.selectConsole('127.0.0.1'), 0)")
            until("app.ftpState", lambda state: state == "available")

        # What the console has, with what this PC has for it in the same list.
        library.open("console-installed")
        cards = library.cards(lambda now: len(now) == 3)
        assert {title: card["state"] for title, card in cards.items()} == {
            "CUSA00002": "missing", "CUSA00003": "there", "CUSA00006": "there"}, cards
        goal = library.panel("installed:CUSA00006")
        assert goal["state"] == "Installed" and goal["rows"] == [["game", "Installed", False]] and not goal["button"], goal

        # Taken off on the console itself: reading the list again says so, also when its folder stays.
        library.open(place)
        library.cards(lambda now: now["CUSA00003"]["state"] == "complete")
        for path in ("app/CUSA00003", "patch/CUSA00003", "../system_data/priv/appmeta/CUSA00003"):
            shutil.rmtree(os.path.normpath(os.path.join(console.data, "..", "user", path)))
        os.mkdir(os.path.join(console.data, "..", "user", "app", "CUSA00003"))
        ask("(shelf.refresh(), 0)")
        library.cards(lambda now: now["CUSA00003"]["state"] == "new")

        # A disc asked for twice, before the first is among the conversions: one.
        discs = os.path.join(console.folder.name, "Discs")
        os.mkdir(discs)
        with open(os.path.join(discs, "Example.iso"), "wb") as out:
            out.write(disc(b"BOOT2 = cdrom0:\\SLES_000.01;1\r\n"))
        ask(f"(shelf.addFolder({json.dumps('file://' + discs)}), 0)")
        library.open(until(f"(shelf.locations.filter(function (place) {{ return place.path === {json.dumps(discs)} }})[0] || {{}}).id || ''", bool))
        console.said.clear()
        ask("(function (key) { shelf.act(key, 'convert'); shelf.act(key, 'convert'); return 0 })(shelf.card(0).key)")
        until("games.conversions.length", lambda count: count > 0)
        time.sleep(1)
        assert ask("games.conversions.length") == 1, ask("games.conversions")
        assert any(entry["said"].startswith("Nothing was sent") for entry in console.said), console.said
        library.open(place)

        # The console gone: nothing can be sent, and it says so.
        console.turn_off()
        until("app.ftpState", lambda state: state != "available")
        off = until(f"[{PANEL}.open]", lambda now: now is False or now == [False])
        off = library.panel("game:CUSA00001")
        assert not off["enabled"] and "does not answer" in off["remark"], off
        cards = library.cards(lambda now: now["CUSA00001"]["state"] == "unknown")
        assert all(card["state"] in ("unknown", "nogame") for card in cards.values()), cards
    print("The library by game: passed")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--gui", required=True)
    parser.add_argument("--mock", required=True)
    arguments = parser.parse_args()
    arguments.cheats = "http://127.0.0.1:1/"
    where = os.path.join(os.path.dirname(os.path.abspath(arguments.mock)), "make_test_pkg.py")
    spec = importlib.util.spec_from_file_location("make_test_pkg", where)
    maker = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(maker)
    by_game(arguments, functools.partial(Console, arguments), *disks(maker))
    return 0


if __name__ == "__main__":
    sys.exit(main())
