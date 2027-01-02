#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""Two consoles, and one of them in use: nothing meant for one ever goes to the other.

Uploads and installs are asked for one console, and the other one is chosen at every moment of each: before it starts, while it
goes, as it ends. Then the two swap addresses with work under way, as a router may do. Then the app is closed half way, a job fails and is tried again, a console is taken off the list, and jobs saved by the version before
this one are taken over. What counts is what each console has on its disk and what its installer was asked for
(orbislink-gui --selftest-consoles).
"""

from __future__ import annotations

import argparse
import http.server
import json
import os
import queue
import shutil
import signal
import socket
import sqlite3
import subprocess
import sys
import tempfile
import threading
import time

from run_integration import child_env, free_port, make_test_pkg

CONSOLES = {"A": "127.0.0.1", "B": "127.0.0.2"}
HOST_IDS = {"A": "02005E10000A", "B": "02005E10000B"}
NAMES = {"A": "Sala PS4", "B": "Quarto PS4"}


class App:
    def __init__(self, gui: str, home: str) -> None:
        environment = child_env() | {"QT_QPA_PLATFORM": "offscreen", "HOME": home,
                                     "XDG_CONFIG_HOME": os.path.join(home, "config")}
        self.process = subprocess.Popen([gui, "--software", "--selftest-consoles"], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                        stderr=open(os.path.join(home, "app.log"), "ab"), text=True, encoding="utf-8",
                                        env=environment)
        self.lines: queue.Queue[dict | None] = queue.Queue()
        self.seen: dict = {}
        self.sent = 0
        threading.Thread(target=self._read, daemon=True).start()

    def _read(self) -> None:
        for line in self.process.stdout:
            if line.startswith("{"):
                self.lines.put(json.loads(line))
        self.lines.put(None)

    def ask(self, command: str) -> None:
        self.process.stdin.write(command + "\n")
        self.process.stdin.flush()
        self.sent += 1

    def wait(self, what: str, wanted, seconds: float = 40) -> None:
        end = time.monotonic() + seconds
        while time.monotonic() < end:
            while not self.lines.empty():
                seen = self.lines.get()
                assert seen is not None, f"{what}: the app closed"
                self.seen = seen
            if self.seen.get("handled") == self.sent and wanted(self.seen):
                return
            time.sleep(0.02)
        raise AssertionError(f"{what}: not in {seconds:.0f} s, last {self.seen}")

    def use(self, letter: str) -> None:
        self.ask("use " + CONSOLES[letter])
        self.wait(f"{letter} in use", lambda seen: seen["inUse"] == CONSOLES[letter])

    def quit(self) -> None:
        self.ask("quit")
        self.process.stdin.close()  # the thread that reads it holds it, and exit() waits for that
        self.process.wait(timeout=30)

    def kill(self) -> None:
        self.process.kill()
        self.process.wait()


def relay_to(server: socket.socket, console: tuple[str, int]) -> None:
    """A second port of the console's FTP server: whoever comes to `server` talks to `console`."""
    def pass_on(source: socket.socket, target: socket.socket) -> None:
        try:
            while data := source.recv(4096):
                target.sendall(data)
            target.shutdown(socket.SHUT_WR)
        except OSError:
            pass

    while True:
        try:
            client = server.accept()[0]
        except OSError:  # closed
            return
        try:
            there = socket.create_connection(console, 5)
        except OSError:
            client.close()
            continue
        there.settimeout(None)
        for pair in ((client, there), (there, client)):
            threading.Thread(target=pass_on, args=pair, daemon=True).start()


def states(seen: dict) -> dict[str, str]:
    return {job["title"]: job["state"] for job in seen["jobs"]}


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--gui", required=True)
    parser.add_argument("--mock", required=True)
    parser.add_argument("--moments", type=int, default=8, help="how many moments of each job the other console is chosen at")
    arguments = parser.parse_args()

    try:
        with socket.create_server((CONSOLES["B"], 0)):
            pass
    except OSError:
        print("not run: this system has no 127.0.0.2")
        return 0

    with tempfile.TemporaryDirectory(prefix="orbislink-consoles-") as home:
        ports = {letter: (free_port(), free_port()) for letter in CONSOLES}
        mocks: dict[str, subprocess.Popen] = {}

        def turn_on(letter: str, address: str) -> None:
            root = os.path.join(home, letter)
            os.makedirs(os.path.join(root, "data", "pkg"), exist_ok=True)
            end = time.monotonic() + 30
            while True:
                process = subprocess.Popen(
                    [sys.executable, arguments.mock, "--print-ports", "--host", address, "--ftp-port", str(ports[letter][0]),
                     "--ftp-greeting", "220 ready",
                     "--api-port", str(ports[letter][1]), "--root", root, "--ftp-slow", "0.02", "--ftp-slow-download", "0.005", "--slow", "0.02"],
                    stdout=subprocess.PIPE, stderr=open(os.path.join(home, letter + ".log"), "ab"), text=True, env=child_env())
                if process.stdout.readline():
                    break
                # A connection of another program can hold one of its ports for a while.
                assert time.monotonic() < end, f"console {letter} does not start: " + open(os.path.join(home, letter + ".log"), encoding="utf-8").read()[-300:]
                time.sleep(0.2)
            threading.Thread(target=lambda out=process.stdout, path=os.path.join(home, letter + ".out"):
                             open(path, "a", encoding="utf-8", buffering=1).writelines(out), daemon=True).start()
            mocks[letter] = process

        def who_answers(others: dict[str, str] = {}) -> None:  # Remote Play's discovery, for the app
            with open(os.path.join(home, "config", "orbislink", "who-answers.json"), "w", encoding="utf-8") as out:
                json.dump({address: HOST_IDS[letter] for letter, address in CONSOLES.items()} | others, out)

        for letter, address in CONSOLES.items():
            turn_on(letter, address)
        config = os.path.join(home, "config", "orbislink")
        os.makedirs(config)

        def settings(in_use: str, *letters: str) -> None:
            with open(os.path.join(config, "settings.json"), "w", encoding="utf-8") as out:
                json.dump({"check_for_updates": False, "first_run_done": True, "console_name": NAMES[in_use],
                           "console_address": CONSOLES[in_use], "stable_channel_defaulted": True,
                           "consoles": [{"name": NAMES[letter], "address": CONSOLES[letter], "type": "ps4",
                                         "host_id": HOST_IDS[letter],
                                         "ftp_port": ports[letter][0], "installer_port": ports[letter][1]}
                                        for letter in letters]}, out)

        asked: dict[str, list[str]] = {"A": [], "B": []}  # every package meant for each

        def package(letter: str, name: str, megabytes: float = 1.5) -> str:
            path = os.path.join(home, f"{letter}-{name}.pkg")
            title = f"CUSA{len(asked['A']) + len(asked['B']) + 10000}"
            with open(path, "wb") as out:
                out.write(make_test_pkg.build_pkg(f"UP0001-{title}_00-ORBISLINKTEST001", f"{letter}-{name}", "gd", "01.00",
                                                  int(megabytes * 1024 * 1024)))
            asked[letter].append(title)
            return path

        def on_disk(letter: str) -> set[str]:
            return {name for _, _, names in os.walk(os.path.join(home, letter)) for name in names}

        def nothing_strayed(when: str) -> None:
            for letter, other in (("A", "B"), ("B", "A")):
                there = [name for name in on_disk(letter) if name.startswith(other + "-")]
                assert not there, f"{when}: {there} of {other} on {letter}"
                with open(os.path.join(home, letter + ".out"), encoding="utf-8") as said:
                    fetched = said.read()
                assert not [title for title in asked[other] if title in fetched], f"{when}: {letter} was asked for {other}'s"
            with open(os.path.join(home, "app.log"), encoding="utf-8", errors="replace") as log:
                assert not [line for line in log if "another console" in line and "refused" in line], when

        # A homebrew store, which keeps a package waiting until it is told to go on.
        served: dict[str, str] = {}
        asked_for, go_on = threading.Event(), threading.Event()

        class Shop(http.server.BaseHTTPRequestHandler):
            def do_GET(self) -> None:
                path = served.get(self.path.split("?")[0])
                if path is None:
                    return self.send_error(404)
                if self.path.startswith("/package"):
                    asked_for.set()
                    go_on.wait(30)
                self.send_response(200)
                self.send_header("Content-Length", str(os.path.getsize(path)))
                self.end_headers()
                with open(path, "rb") as whole:
                    self.wfile.write(whole.read())

            def log_message(self, *_) -> None:
                pass

        shop = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Shop)
        threading.Thread(target=shop.serve_forever, daemon=True).start()

        def posts_made() -> int:
            with open(os.path.join(home, "app.log"), encoding="utf-8", errors="replace") as log:
                return log.read().count("Services: one post for each console")

        settings("A", "A", "B")
        who_answers()
        app = App(arguments.gui, home)
        try:
            ready = lambda seen: seen["ftp"] and seen["installer"]
            app.wait("the first console answers", ready)
            app.use("B")
            app.wait("the second one answers", ready)
            app.use("A")

            # Each card says whose the job is once another console is in use, also when nothing else of it changes.
            app.ask(f"send {package('A', 'alone')}")
            app.wait("sent", lambda seen: states(seen).get("A-alone") == "completed" and not seen["busy"])
            for letter, name in (("B", NAMES["A"]), ("A", "")):
                app.use(letter)
                app.wait("its card says whose it is", lambda seen: [job["console"] for job in seen["jobs"]] == [name])

            # Each job of one, and the other one chosen `moment` after it was asked for, with a job of its own.
            for command in ("send", "install"):
                for moment in range(arguments.moments):
                    first, second = ("A", "B") if moment % 2 == 0 else ("B", "A")
                    app.use(first)
                    app.wait("it answers", ready)
                    names = [f"{command}{moment}x", f"{command}{moment}y"]
                    for name in names:
                        app.ask(f"{command} {package(first, name)}")
                    time.sleep(moment * 0.08)
                    app.use(second)
                    app.wait("the other one answers", ready)
                    app.ask(f"{command} {package(second, names[0])}")
                    wanted = {f"{first}-{names[0]}", f"{first}-{names[1]}", f"{second}-{names[0]}"}
                    app.wait(f"{command}, changed after {moment * 80} ms: all done",
                             lambda seen: not seen["busy"] and all(states(seen).get(title) == "completed" for title in wanted), 60)
                    nothing_strayed(f"{command} {moment}")
                    if command == "send":
                        assert f"{first}-{names[1]}.pkg" in on_disk(first) and f"{second}-{names[0]}.pkg" in on_disk(second)
                    else:
                        with open(os.path.join(home, first + ".out"), encoding="utf-8") as said:
                            assert f"asked for {first}-{names[1]} " in said.read()
                print(f"[ok]   {command}: the other console chosen at {arguments.moments} moments, and each got only its own",
                      flush=True)

            # Closed with jobs of both, and opened with the other one in use.
            app.use("A")
            app.wait("it answers", ready)
            for name in ("late1", "late2", "late3"):
                app.ask(f"send {package('A', name, 6)}")
            app.wait("one is under way", lambda seen: "sending" in states(seen).values())
            app.use("B")
            app.wait("the other one answers", ready)
            app.quit()
            saved = json.load(open(os.path.join(config, "queues.json"), encoding="utf-8"))
            assert {entry["name"] for entry in saved["consoles"].values() if entry["tasks"]} <= {NAMES["A"]}, saved
            app = App(arguments.gui, home)
            app.wait("opened again with the other one in use: the first one's jobs go on, there",
                     lambda seen: seen["inUse"] == CONSOLES["B"] and not seen["busy"]
                     and all(states(seen).get(f"A-late{i}") == "completed" for i in (1, 2, 3)), 90)
            nothing_strayed("opened again")
            assert {f"A-late{i}.pkg" for i in (1, 2, 3)} <= on_disk("A")
            print("[ok]   closed half way and opened with another console in use: each job went on where it was", flush=True)

            # The PC loses power: what was sent is not sent again, and what was not is.
            app.use("A")
            app.wait("it answers", ready)
            for name, size in (("cut1", 0.1), ("cut2", 40), ("cut3", 0.1)):
                app.ask(f"send {package('A', name, size)}")
            app.wait("the first is there", lambda seen: states(seen).get("A-cut1") == "completed"
                     and states(seen).get("A-cut2") == "sending")
            time.sleep(3)  # it is kept two seconds after a change
            app.wait("the second is still going", lambda seen: states(seen).get("A-cut2") == "sending")
            app.kill()
            os.remove(os.path.join(home, "A-cut1.pkg"))  # sent again, it would fail
            app = App(arguments.gui, home)
            app.wait("opened again, it goes on", lambda seen: not seen["busy"]
                     and all(states(seen).get(f"A-cut{i}") == "completed" for i in (1, 2, 3)), 90)
            nothing_strayed("killed")
            print("[ok]   killed half way: what was done stays done, and the rest goes on", flush=True)

            # Pause is of every console, and neither what is paused nor what waits for a console that is off holds the others.
            for letter in ("B", "A"):
                app.use(letter)
                app.wait("it answers", ready)
            app.ask("pause")
            for letter in ("A", "B"):
                app.use(letter)
                app.wait("it answers, paused too", lambda seen: ready(seen) and seen["paused"])
                app.ask(f"send {package(letter, 'paused')}")
            app.ask(f"send-to {CONSOLES['A']} {package('A', 'paused2')}")
            time.sleep(1.5)
            app.wait("nothing went", lambda seen: {states(seen).get(name) for name in ("A-paused", "A-paused2", "B-paused")}
                     == {"pending"})
            # Nor do the settings, saved meanwhile, take it back; and the list says which console each is for.
            app.ask("set ftpAdvancedMode true")
            time.sleep(1.5)
            app.wait("still paused", lambda seen: ready(seen) and seen["paused"] and set(
                states(seen).get(name) for name in ("A-paused", "A-paused2", "B-paused")) == {"pending"})
            whose = {job["title"]: (job["console"], job["down"]) for job in app.seen["jobs"]}
            assert whose["B-paused"] == ("", False) and whose["A-paused"] == (NAMES["A"], True), whose
            assert whose["A-paused2"] == (NAMES["A"], False), whose
            app.ask("resume")
            app.wait("all go on", lambda seen: not seen["busy"] and not seen["paused"] and all(
                states(seen).get(name) == "completed" for name in ("A-paused", "A-paused2", "B-paused")))
            nothing_strayed("paused")
            print("[ok]   one pause for every console, and what waits does not keep another from being chosen", flush=True)

            # How many files of a console are copied at the same time is its own number, and is used while they are copied.
            app.use("A")
            app.wait("it answers", ready)
            here = os.path.join(home, "here")
            os.makedirs(here)
            many = {f"A-many{number}.bin": bytes([number]) * 6000000 for number in range(12)}
            for name, content in many.items():
                with open(os.path.join(home, "A", "data", "pkg", name), "wb") as out:
                    out.write(content)

            def on_their_way() -> int:
                return sum(name.endswith(".part") for name in os.listdir(here))

            for name in many:
                app.ask(f"download 6000000 {here} /data/pkg/{name}")
            most = 0
            app.wait("the first goes", lambda seen: on_their_way() == 1)
            app.ask("set ftpMaxConnections 4")

            def copied(seen: dict) -> bool:
                nonlocal most
                most = max(most, on_their_way())
                return seen["copies"].count("done") == len(many)

            app.wait("all are here", copied)
            assert most == 4, f"{most} at the same time, and not 4"
            for name, content in many.items():
                with open(os.path.join(here, name), "rb") as got:
                    assert got.read() == content, name
            with open(os.path.join(config, "settings.json"), encoding="utf-8") as saved:
                numbers = {console["address"]: console.get("ftp_max_connections") for console in json.load(saved)["consoles"]}
            assert numbers[CONSOLES["A"]] == 4 and numbers[CONSOLES["B"]] is None, numbers
            app.ask("set ftpMaxConnections 1")
            print("[ok]   several files of a console at the same time, from the moment it is asked for", flush=True)

            # Pressed while each sends: the one under way ends, and the next of neither starts. What the windows alone look at,
            # saved in the settings, starts nothing over.
            for letter in ("A", "B"):
                for name, size in (("long", 25), ("next", 0.1)):
                    app.ask(f"send-to {CONSOLES[letter]} {package(letter, name, size)}")
            app.wait("both at work", lambda seen: states(seen).get("A-long") == states(seen).get("B-long") == "sending")
            made = posts_made()
            app.ask("set theme light")
            app.ask("pause")
            app.wait("those under way end", lambda seen: states(seen).get("A-long") == states(seen).get("B-long") == "completed")
            time.sleep(1.5)
            app.wait("and the next wait", lambda seen: states(seen).get("A-next") == states(seen).get("B-next") == "pending")
            assert posts_made() == made, "the settings stopped them"
            app.ask("resume")
            app.wait("they go on", lambda seen: states(seen).get("A-next") == states(seen).get("B-next") == "completed")
            nothing_strayed("paused at work")
            print("[ok]   paused while two consoles are sent to: neither starts another, and a new theme stops nothing", flush=True)

            # The last job of a console not in use is cancelled: what was sent of it does not stay there.
            app.use("A")
            app.wait("it answers", ready)
            app.ask(f"send-to {CONSOLES['B']} {package('B', 'dropped', 25)}")
            app.wait("it is there in part", lambda seen: any("B-dropped" in name for name in on_disk("B")))
            mocks["B"].send_signal(signal.SIGSTOP)  # slow to answer: the job ends, and what it sent is still being taken off
            app.ask("cancel B-dropped")
            app.wait("cancelled", lambda seen: states(seen).get("B-dropped") == "cancelled")
            time.sleep(1)
            mocks["B"].send_signal(signal.SIGCONT)
            for _ in range(100):
                if not any("B-dropped" in name for name in on_disk("B")):
                    break
                time.sleep(0.1)
            assert not any("B-dropped" in name for name in on_disk("B")), "half of it stayed there"
            print("[ok]   cancelled on a console not in use, nothing of it stays there", flush=True)

            # The settings are saved while each console installs: neither install starts over. What changed in the connection is
            # used once they end: with the wrong port the next one waits for an installer, and it goes on with the right one.
            def times_asked(title: str) -> int:
                with open(os.path.join(home, title[0] + ".out"), encoding="utf-8") as out:
                    return out.read().count(f"asked for {title} ")

            app.use("A")
            app.wait("it answers", ready)
            both, after = [(CONSOLES[letter], package(letter, "kept", 90)) for letter in ("A", "B")], package("A", "after")
            for address, path in both:
                app.ask(f"install-on {address} {path}")
            app.ask("install " + after)
            app.wait("both install", lambda seen: states(seen).get("A-kept") == states(seen).get("B-kept") == "installing")
            for change in ("", " consoleName " + NAMES["A"] + " 2", " checkAlreadyInstalled false", " restrictToConsoleIp true",
                           " consoleName " + NAMES["A"]):
                app.ask("set" + change)
            app.wait("nothing waits for them", lambda seen: seen["status"] == "Settings saved.")
            wrong = free_port()
            for change in (f"httpPort {free_port()}", "ftpMaxConnections 2", f"installerPort {wrong}"):
                app.ask("set " + change)
            app.wait("and this does", lambda seen: "once the install under way ends" in seen["status"])
            app.wait("still installing", lambda seen: states(seen).get("A-kept") == states(seen).get("B-kept") == "installing")
            app.wait("both end", lambda seen: states(seen).get("A-kept") == states(seen).get("B-kept") == "completed")
            assert times_asked("A-kept") == times_asked("B-kept") == 1, "an install started over"
            app.wait("the next waits for an installer", lambda seen: seen["paused"] and states(seen).get("A-after") == "pending")
            app.ask(f"set installerPort {ports['A'][1]}")
            app.wait("and goes with the right port", lambda seen: states(seen).get("A-after") == "completed")
            nothing_strayed("the settings saved")
            print("[ok]   the settings saved while two consoles install: neither starts over, and what changed is used after", flush=True)

            # Another address typed during an install, and cancelled then: the console that has it is told. Another FTP port stays as typed.
            def installing(name: str) -> None:
                app.ask("install " + package("A", name, 90))
                app.wait("it installs", lambda seen: states(seen).get("A-" + name) == "installing")

            relay = socket.create_server((CONSOLES["A"], 0))
            threading.Thread(target=relay_to, args=(relay, (CONSOLES["A"], ports["A"][0])), daemon=True).start()
            installing("typed")
            app.ask(f"set ftpPort {relay.getsockname()[1]}")
            app.wait("kept for later", lambda seen: "once the install under way ends" in seen["status"])
            for before, now in ((CONSOLES["B"], "127.0.0.7"), ("127.0.0.7", CONSOLES["B"])):
                app.ask(f"move {before} {now}")
                app.wait("the other one has nothing to wait for", lambda seen: seen["status"] == f"Console {NAMES['B']} saved.", 5)
            for _ in range(3):
                app.ask("check")
                time.sleep(1)
            with open(os.path.join(config, "settings.json"), encoding="utf-8") as saved:
                kept = [console["ftp_port"] for console in json.load(saved)["consoles"] if console["address"] == CONSOLES["A"]]
            assert kept == [relay.getsockname()[1]], "the port typed was taken back"
            app.ask("set consoleAddress 127.0.0.9")
            app.wait("kept too", lambda seen: seen["inUse"] == "127.0.0.9")
            app.ask("cancel A-typed")
            app.wait("cancelled", lambda seen: states(seen).get("A-typed") == "cancelled")
            for command in ("stop_task", "unregister_task"):
                with open(os.path.join(home, "A.out"), encoding="utf-8") as out:
                    assert f"Installer: {command} A-typed" in out.read(), "the console was not told"
            app.ask(f"move 127.0.0.9 {CONSOLES['A']}")
            app.wait("it answers, on the port typed", ready)
            app.ask(f"set ftpPort {ports['A'][0]}")
            app.wait("and on its own", ready)
            print("[ok]   an address or an FTP port typed during an install: a cancel still reaches it, and the port stays", flush=True)

            # A wrong address typed during an install, and the right one put back by the app itself: the install was there all along.
            installing("mistyped")
            app.ask("set consoleAddress 127.0.0.9")
            app.wait("kept for later", lambda seen: seen["inUse"] == "127.0.0.9")
            app.ask("check")
            app.wait("the app finds where it is", lambda seen: seen["inUse"] == CONSOLES["A"], 70)
            app.wait("it installs to the end", lambda seen: states(seen).get("A-mistyped") == "completed" and ready(seen))
            with open(os.path.join(home, "A.out"), encoding="utf-8") as out:
                assert "stop_task A-mistyped" not in out.read(), "the install began anew"
            print("[ok]   a wrong address corrected by the app does not begin an install anew", flush=True)

            # One that gets another address, typed before it is there; the old one is somebody else's by then.
            # What it was installing does not wait at the old one, and the window never stops.
            installing("away")
            before, gone = CONSOLES["A"], mocks["A"]
            gone.send_signal(signal.SIGSTOP)  # nobody there: silence, and not a refusal
            who_answers({before: ""})  # nor to the search, or the app would put that address back by itself
            CONSOLES["A"] = "127.0.0.6"
            app.ask(f"move {before} {CONSOLES['A']}")
            app.wait("it waits for the install", lambda seen: "once the install under way ends" in seen["status"])
            time.sleep(1)
            turn_on("A", CONSOLES["A"])
            who_answers({before: "0102030405060708"})
            end = time.monotonic() + 40
            while states(app.seen).get("A-away") != "completed":
                since = time.monotonic()
                app.ask("still there")
                app.wait("the window answers", lambda seen: True)
                assert time.monotonic() - since < 3, f"the window stopped for {time.monotonic() - since:.0f} s"
                assert since < end, "it does not install where it is now"
                time.sleep(0.1)
            app.wait("it answers there", ready)
            for process in (gone, mocks["A"]):
                process.kill()
                process.wait()
            CONSOLES["A"] = before
            turn_on("A", before)
            who_answers()
            app.ask(f"move 127.0.0.6 {before}")
            app.wait("and back", ready)
            print("[ok]   an address typed for a console that is there already is used at once", flush=True)

            # An upload cancelled, and the connection's settings saved at once: what it left on the console is taken off all the same.
            for number, advanced in enumerate(("false", "true")):
                app.ask(f"send {package('A', f'half{number}', 25)}")
                app.wait("it is there in part", lambda seen: any(f"A-half{number}" in one for one in on_disk("A")))
                mocks["A"].send_signal(signal.SIGSTOP)
                app.ask(f"cancel A-half{number}")
                app.wait("cancelled", lambda seen: states(seen).get(f"A-half{number}") == "cancelled")
                app.ask(f"set ftpAdvancedMode {advanced}")
                time.sleep(1)
                mocks["A"].send_signal(signal.SIGCONT)
                app.wait("it answers", lambda seen: ready(seen) and not seen["busy"])
                end = time.monotonic() + 10
                while any(f"A-half{number}" in one for one in on_disk("A")):
                    assert time.monotonic() < end, "half a file stays on the console"
                    time.sleep(0.2)
            print("[ok]   settings saved while a cancelled upload is taken off do not leave half of it there", flush=True)

            # The same, and the console is at another address by now, typed at once: what stays at the old one keeps nothing waiting.
            app.ask(f"send {package('A', 'left', 25)}")
            app.wait("it is there in part", lambda seen: any("A-left" in one for one in on_disk("A")))
            before, gone = CONSOLES["A"], mocks["A"]
            gone.send_signal(signal.SIGSTOP)
            who_answers({before: ""})
            app.ask("cancel A-left")
            app.wait("cancelled", lambda seen: states(seen).get("A-left") == "cancelled")
            CONSOLES["A"] = "127.0.0.6"
            turn_on("A", CONSOLES["A"])
            who_answers()
            app.ask(f"move {before} {CONSOLES['A']}")
            app.ask(f"send {package('A', 'late', 0.2)}")
            app.wait("it is used where it is", lambda seen: states(seen).get("A-late") == "completed", 12)
            for process in (gone, mocks["A"]):
                process.kill()
                process.wait()
            CONSOLES["A"] = before
            turn_on("A", before)
            who_answers()
            app.ask(f"move 127.0.0.6 {before}")
            app.wait("and back", ready)
            print("[ok]   a new address typed while a cancelled upload is taken off the old one is used at once", flush=True)

            # The console goes to rest in the middle of its uploads: they wait, and go on by themselves once it is back.
            resting = ["A-rest1", "A-rest2", "A-rest3"]
            for number in (1, 2, 3):
                app.ask(f"send {package('A', f'rest{number}', 4)}")
            app.wait("the first is there in part", lambda seen: any("A-rest1" in one for one in on_disk("A")))
            mocks["A"].kill()
            mocks["A"].wait()
            who_answers({before: ""})
            waiting = lambda seen: all(states(seen).get(name) == "pending" for name in resting)
            app.wait("they wait", waiting)
            time.sleep(8)
            app.wait("none of them failed", waiting, 1)
            turn_on("A", before)
            who_answers()
            app.wait("they go on", lambda seen: all(states(seen).get(name) == "completed" for name in resting), 60)
            print("[ok]   uploads wait for a console that went to rest, and go on by themselves", flush=True)

            # A failed one is tried again on its own console, not on the one in use.
            app.use("A")
            app.wait("it answers", ready)
            app.ask(f"send {package('A', 'before', 6)}")
            lost = package("A", "lost")
            app.ask("send " + lost)
            app.wait("it waits for the first", lambda seen: states(seen).get("A-lost") == "pending")
            os.rename(lost, lost + ".away")
            app.wait("its file is gone: it failed", lambda seen: states(seen).get("A-lost") == "error" and not seen["busy"])
            os.rename(lost + ".away", lost)
            app.use("B")
            app.wait("the other one answers", ready)
            app.ask("retry A-lost")
            app.wait("not on the console in use, and it says so",
                     lambda seen: NAMES["A"] in seen["said"] and states(seen)["A-lost"] == "error")
            app.use("A")
            app.wait("it answers", ready)
            app.ask("retry A-lost")
            app.wait("on its own, it goes", lambda seen: states(seen).get("A-lost") == "completed")
            nothing_strayed("tried again")
            print("[ok]   a failed job goes to its own console, or says which one to choose", flush=True)

            # Two sent at once whose names are there already: each is asked about, and each goes.
            again = [package("A", name, 3) for name in ("before", "lost")]
            for path in again:
                app.ask("send " + path)
            app.wait("it asks about one", lambda seen: seen["asked"])
            first = app.seen["asked"]
            app.ask("answer overwrite")
            app.wait("then about the other", lambda seen: seen["asked"] not in ("", first))
            app.ask("answer overwrite")
            app.wait("nothing else is asked", lambda seen: not seen["asked"] and not seen["busy"])
            for path in again:
                there = [os.path.join(folder, name) for folder, _, names in os.walk(os.path.join(home, "A")) for name in names
                         if name == os.path.basename(path)]
                assert [os.path.getsize(name) for name in there] == [os.path.getsize(path)], f"{path} was not replaced"
            # Two of one name, from two folders: the second is offered a name that is still free once the first took its own.
            for number in (1, 2):
                folder = os.path.join(home, f"other{number}")
                os.makedirs(folder)
                with open(os.path.join(folder, "A-lost.pkg"), "wb") as out:
                    out.write(make_test_pkg.build_pkg("UP0001-CUSA00000_00-ORBISLINKTEST001", "A-lost", "gd", "01.00", 100000 * number))
                app.ask("send " + os.path.join(folder, "A-lost.pkg"))
            app.wait("it asks about the first", lambda seen: seen["asked"])
            first = app.seen["asked"]
            app.ask("answer rename")
            app.wait("then about the second, with another name", lambda seen: seen["asked"] not in ("", first))
            second = app.seen["asked"]
            app.ask("answer rename")
            app.wait("nothing else is asked", lambda seen: not seen["asked"] and not seen["busy"])
            assert {first, second} <= on_disk("A"), f"{first} and {second} are not both there"
            # Its turn comes with the console off: it is asked all the same, from what was seen before and what was queued since.
            for number in (1, 2):
                app.ask("send " + os.path.join(home, f"other{number}", "A-lost.pkg"))
            app.wait("it asks about one", lambda seen: seen["asked"])
            first = app.seen["asked"]
            mocks["A"].kill()
            mocks["A"].wait()
            app.ask("answer rename")
            app.wait("then about the other, with another name", lambda seen: seen["asked"] not in ("", first))
            assert app.seen["asked"] not in on_disk("A"), "a name that was there is offered"
            turn_on("A", CONSOLES["A"])
            app.ask("answer skip")
            app.wait("nothing else is asked, and it answers again", lambda seen: not seen["asked"] and not seen["busy"] and ready(seen))
            print("[ok]   two questions about names already there: neither takes the other's place", flush=True)

            # Several wait, and the console of one says nothing any more: none of them waits for it.
            app.use("B")
            app.wait("it answers", ready)
            twice = [package("B", name) for name in ("twice1", "twice2")]
            for path in twice:
                app.ask("send " + path)
            app.wait("both there", lambda seen: all(states(seen).get(f"B-twice{number}") == "completed" for number in (1, 2)))
            app.ask("send " + twice[0])
            app.wait("it asks about the first", lambda seen: seen["asked"] == "B-twice1-1.pkg")
            app.ask("send " + twice[1])
            app.wait("the second waits", lambda seen: "already on the console" in seen["status"])
            time.sleep(1)
            app.use("A")
            app.wait("it answers", ready)
            app.ask("send " + os.path.join(home, "other1", "A-lost.pkg"))
            time.sleep(1)
            mocks["B"].send_signal(signal.SIGSTOP)
            app.ask("answer skip")
            app.wait("the second of the silent one, at once", lambda seen: seen["asked"] == "B-twice2-1.pkg", 5)
            assert app.seen["askedFor"] == NAMES["B"], "it does not say that it is about the other console"
            app.ask("answer skip")
            app.wait("and the one of the console in use", lambda seen: seen["asked"].startswith("A-lost") and not seen["askedFor"], 5)
            app.ask("answer skip")
            mocks["B"].send_signal(signal.SIGCONT)
            app.wait("nothing else is asked", lambda seen: not seen["asked"] and not seen["busy"])
            print("[ok]   questions about names do not wait for a console that says nothing", flush=True)

            # A question waits while an upload of that name ends: the name is there when its turn comes, and it is asked about.
            first, slow = package("A", "asks", 0.2), package("A", "slow", 12)
            app.ask("send " + first)
            app.wait("there", lambda seen: states(seen).get("A-asks") == "completed")
            app.ask("send " + slow)
            app.wait("on its way", lambda seen: states(seen).get("A-slow") == "sending")
            app.ask("send " + first)
            app.wait("it asks about the first", lambda seen: seen["asked"] == "A-asks-1.pkg")
            shutil.copy(first, os.path.join(home, "other1", "A-slow.pkg"))
            app.ask("send " + os.path.join(home, "other1", "A-slow.pkg"))
            app.wait("the second waits", lambda seen: "already on the console" in seen["status"])
            assert states(app.seen).get("A-slow") == "sending", "it ended too soon to tell"
            app.wait("the upload ends", lambda seen: states(seen).get("A-slow") == "completed")
            app.ask("answer skip")
            app.wait("it is asked about", lambda seen: seen["asked"] == "A-slow-1.pkg", 5)
            app.ask("answer skip")
            app.wait("nothing else is asked", lambda seen: not seen["asked"] and not seen["busy"])
            print("[ok]   a name that an upload put there while its question waited is asked about", flush=True)

            # A list of files that comes late, from a console no longer in use, is not shown: what is deleted from it would go to the other.
            app.use("A")
            app.wait("its files are listed", lambda seen: ready(seen) and any(name.startswith("A-") for name in seen["files"]))
            mocks["A"].send_signal(signal.SIGSTOP)
            app.ask("list")
            app.use("B")
            app.wait("the other one answers", ready)
            mocks["B"].send_signal(signal.SIGSTOP)
            mocks["A"].send_signal(signal.SIGCONT)
            shown = []
            for _ in range(20):
                time.sleep(0.1)
                while not app.lines.empty():
                    app.seen = app.lines.get()
                    shown += [name for name in app.seen["files"] if name.startswith("A-")]
            mocks["B"].send_signal(signal.SIGCONT)
            assert not shown, f"{shown[0]} of A listed with B in use"
            app.wait("its own are listed", lambda seen: any(name.startswith("B-") for name in seen["files"]))
            print("[ok]   a late list of files of another console is not shown", flush=True)

            # One that went to rest with its files on screen: choosing it again, and another after it, stops the window for nobody.
            app.use("A")
            app.wait("its files are listed", lambda seen: ready(seen) and any(name.startswith("A-") for name in seen["files"]))
            app.use("B")
            app.wait("the other one answers", ready)
            mocks["A"].send_signal(signal.SIGSTOP)
            time.sleep(1)
            for letter in ("A", "B"):
                since = time.monotonic()
                app.use(letter)
                took = time.monotonic() - since
                assert took < 5, f"the window stopped for {took:.0f} s"
            mocks["A"].send_signal(signal.SIGCONT)
            print("[ok]   a console that went to rest does not stop the window", flush=True)

            # What took its time to get ready (a Store's package, a conversion) goes to the console it was got ready for.
            app.use("B")
            app.wait("the other one answers", ready)
            for command, name in (("send-to", "made"), ("install-on", "fetched")):
                app.ask(f"{command} {CONSOLES['A']} {package('A', name)}")
                app.wait(f"{command}: done", lambda seen: states(seen).get("A-" + name) == "completed" and not seen["busy"])
            nothing_strayed("ready later")
            assert "A-made.pkg" in on_disk("A")
            print("[ok]   what gets ready while another console is in use goes to its own", flush=True)

            # The other one gets a new address with work to do: it goes on there.
            app.use("B")
            app.wait("it answers", ready)
            for name in ("moved1", "moved2"):
                app.ask(f"install {package('B', name, 6)}")
            app.wait("one is under way", lambda seen: "installing" in states(seen).values() or "sending" in states(seen).values())
            app.use("A")
            mocks["B"].kill()
            mocks["B"].wait()
            turn_on("B", "127.0.0.3")
            before, CONSOLES["B"] = CONSOLES["B"], "127.0.0.3"
            who_answers()
            app.ask(f"move {before} 127.0.0.3")
            app.wait("its jobs end there", lambda seen: not seen["busy"]
                     and all(states(seen).get(title) == "completed" for title in ("B-moved1", "B-moved2")), 90)
            nothing_strayed("another address")
            print("[ok]   the console not in use gets another address: its jobs follow it", flush=True)

            # The two swap addresses, with work under way on one and waiting on both.
            app.use("B")
            app.wait("it answers", ready)
            app.use("A")
            app.wait("it answers", ready)
            for swap in range(4):
                names = {letter: [f"{letter}-swap{swap}{i}" for i in "xyz"] for letter in CONSOLES}
                for letter in ("B", "A") if swap % 2 else ("A", "B"):
                    app.use(letter)
                    app.wait("it answers", ready)
                    for name in names[letter]:
                        app.ask(f"{'install' if swap > 1 else 'send'} {package(letter, name[2:], 4)}")
                app.wait("both at work", lambda seen: {"installing", "sending"} & set(states(seen).values()))
                time.sleep(0.2 * swap)
                for process in mocks.values():
                    process.kill()
                    process.wait()
                CONSOLES["A"], CONSOLES["B"] = CONSOLES["B"], CONSOLES["A"]
                who_answers()
                for letter, address in CONSOLES.items():
                    turn_on(letter, address)
                # What was under way when the console went may have failed, as on any cut; it is tried again on its own.
                over = lambda seen: not seen["busy"]
                app.wait("the app finds each where it is now", lambda seen: all(
                    seen["saved"][NAMES[letter]] == address for letter, address in CONSOLES.items()), 90)
                for letter in CONSOLES:
                    app.use(letter)
                    app.wait("it answers there", lambda seen: over(seen) and ready(seen), 90)
                    for name in names[letter]:
                        if states(app.seen).get(name) == "error":
                            app.ask("retry " + name)
                    app.wait("all of its own is done there", lambda seen: over(seen) and all(
                        states(seen).get(name) == "completed" for name in names[letter]), 90)
                nothing_strayed(f"swap {swap}")
                if swap < 2:
                    assert all(f"{name}.pkg" in on_disk(letter) for letter in CONSOLES for name in names[letter])
            print("[ok]   the two swap addresses: each job ends on its own console, wherever that is", flush=True)

            # An address where another one answers, typed for one with work to do: it waits, until its owner saves it as that one's.
            for number, change in enumerate(("set consoleAddress 127.0.0.9", f"move {CONSOLES['A']} 127.0.0.9")):
                wrong = f"A-wrong{number}"
                app.use("A")
                app.wait("it answers", ready)
                app.ask("pause")
                app.ask(f"send {package('A', f'wrong{number}')}")
                app.wait("it waits", lambda seen: states(seen).get(wrong) == "pending")
                mocks["A"].kill()  # still there, the app would put its address back by itself
                mocks["A"].wait()
                with open(os.path.join(config, "who-answers.json"), "w", encoding="utf-8") as out:
                    json.dump({CONSOLES["B"]: HOST_IDS["B"], "127.0.0.9": "02005E1000EE"}, out)
                app.ask(change)
                app.ask("resume")
                app.wait("it says that another one answers there", lambda seen: "nother console" in seen["said"]
                         and "127.0.0.9" in seen["saved"].values() and states(seen).get(wrong) == "pending", 60)
                who_answers()
                turn_on("A", CONSOLES["A"])
                app.ask(f"move 127.0.0.9 {CONSOLES['A']}")
                app.wait("back at its own: it goes", lambda seen: states(seen).get(wrong) == "completed", 60)
            print("[ok]   work to do does not go to another console because its address was typed", flush=True)

            # The other one's address, typed in the settings: that one is chosen, and what this one has to do stays with it.
            app.use("A")
            app.wait("it answers", ready)
            for name in ("typed1", "typed2"):
                app.ask(f"send {package('A', name, 6)}")
            app.wait("one is under way", lambda seen: "sending" in states(seen).values())
            app.ask("set consoleAddress " + CONSOLES["B"])
            app.wait("the other one is in use, both where they were, and the jobs done", lambda seen: seen["inUse"] == CONSOLES["B"]
                     and seen["saved"] == {NAMES[letter]: address for letter, address in CONSOLES.items()}
                     and all(states(seen).get(title) == "completed" for title in ("A-typed1", "A-typed2")), 60)
            nothing_strayed("typed")
            # And where the other one is now, before the app finds that out: it goes to nobody, until each has its own.
            app.use("A")
            app.wait("it answers", ready)
            app.ask(f"send {package('A', 'taken', 12)}")
            app.wait("under way", lambda seen: states(seen).get("A-taken") == "sending")
            for process in mocks.values():
                process.kill()
                process.wait()
            was, CONSOLES["B"] = dict(CONSOLES), "127.0.0.5"
            with open(os.path.join(config, "who-answers.json"), "w", encoding="utf-8") as out:
                json.dump({CONSOLES["B"]: HOST_IDS["B"]}, out)
            turn_on("B", CONSOLES["B"])
            app.ask(f"move {was['A']} {CONSOLES['B']}")
            app.wait("it waits, and says so", lambda seen: "another saved console also uses" in seen["said"], 40)
            time.sleep(3)
            nothing_strayed("an address of the other")
            CONSOLES["A"] = "127.0.0.6"
            who_answers()
            turn_on("A", CONSOLES["A"])
            app.ask(f"move {CONSOLES['B']} {CONSOLES['A']}")
            app.ask(f"move {was['B']} {CONSOLES['B']}")
            app.wait("each has its own", ready, 40)
            app.ask("retry A-taken")
            app.wait("it goes where it was meant to", lambda seen: states(seen).get("A-taken") == "completed", 60)
            nothing_strayed("each its own address")
            print("[ok]   the address of the other one, typed or in the list, takes nothing to it", flush=True)

            # Taken off the list with work to do: it ends there, and goes to nobody.
            app.use("A")
            app.wait("it answers", ready)
            for path in [package("A", name, 30) for name in ("off1", "off2")]:  # both made first: the sending takes less
                app.ask("send " + path)
            app.wait("one is under way", lambda seen: "sending" in states(seen).values())
            app.use("B")
            app.ask("forget " + CONSOLES["A"])
            app.wait("its jobs end", lambda seen: states(seen).get("A-off1") == states(seen).get("A-off2") == "cancelled")
            app.ask("retry A-off2")
            app.wait("and cannot start again elsewhere",
                     lambda seen: NAMES["A"] in seen["said"] and "list" in seen["said"] and not seen["busy"])
            app.quit()
            app = App(arguments.gui, home)
            app.wait("opened again: they are still in the history, and nothing runs",
                     lambda seen: seen["ftp"] and not seen["busy"] and states(seen).get("A-off2") == "cancelled")
            app.quit()
            nothing_strayed("off the list")
            assert "A-off2.pkg" not in on_disk("A") | on_disk("B")
            print("[ok]   a console off the list: its jobs end, and nobody gets them", flush=True)

            # The queue of the version before, which said nothing of consoles: it was for the one in use.
            os.remove(os.path.join(config, "queues.json"))
            settings("B", "A", "B")
            old = package("B", "old")
            with open(os.path.join(config, "queue.json"), "w", encoding="utf-8") as out:
                json.dump({"tasks": [{"id": "q1", "local_path": old, "mode": "ftp", "state": "pending", "title": "B-old",
                                      "title_id": asked["B"][-1], "category": "gd",
                                      "total_bytes": os.path.getsize(old)}]}, out)
            app = App(arguments.gui, home)
            app.use("A")
            app.wait("the old queue goes on where it was going",
                     lambda seen: seen["inUse"] == CONSOLES["A"] and states(seen).get("B-old") == "completed")
            nothing_strayed("the old queue")
            assert "B-old.pkg" in on_disk("B")
            print("[ok]   the queue saved by the version before is of the console that was in use", flush=True)
            app.quit()

            # A copy from one to install on the other, cut short by the app closing. Until it opens again they swap addresses, and
            # both have a file of that name in that place.
            meant = package("B", "copied", 24)
            with open(meant, "rb") as whole:
                bytes_of_it = whole.read()
            for letter, content in (("A", bytes_of_it), ("B", bytes(len(bytes_of_it)))):
                os.makedirs(os.path.join(home, letter, "data", "games"), exist_ok=True)
                with open(os.path.join(home, letter, "data", "games", "copied.pkg"), "wb") as out:
                    out.write(content)
            here = os.path.join(home, "copies")
            app = App(arguments.gui, home)
            app.use("A")
            app.wait("it answers", ready)
            # First they swap while it goes, with the app open: what comes after that is of the other one.
            app.ask(f"copy {CONSOLES['B']} {len(bytes_of_it)} /data/games/copied.pkg {here}")
            app.wait("the copy started", lambda seen: os.path.exists(os.path.join(here, "copied.pkg.part"))
                     and os.path.getsize(os.path.join(here, "copied.pkg.part")) > 1000000)
            for process in mocks.values():
                process.kill()
                process.wait()
            CONSOLES["A"], CONSOLES["B"] = CONSOLES["B"], CONSOLES["A"]
            who_answers()
            for letter, address in CONSOLES.items():
                turn_on(letter, address)
            app.wait("the app finds each where it is now", lambda seen: all(
                seen["saved"][NAMES[letter]] == address for letter, address in CONSOLES.items()), 90)
            with open(os.path.join(here, "copied.pkg.part"), "rb") as part:
                assert bytes_of_it.startswith(part.read()), "part of it is of the other console"
            app.ask("go-on copied")
            app.wait("it goes on from the first, and installs on the second",
                     lambda seen: states(seen).get("B-copied") == "completed", 60)
            with open(os.path.join(here, "copied.pkg"), "rb") as copied:
                assert copied.read() == bytes_of_it, "part of it is of the other console"
            os.remove(os.path.join(here, "copied.pkg"))
            # It is not of the size the list had: what goes on from the start of an older one is not taken for the game.
            with open(os.path.join(here, "copied.pkg.part"), "wb") as part:
                part.write(b"older" * 1000)
            app.ask(f"copy {CONSOLES['B']} {len(bytes_of_it) + 1} /data/games/copied.pkg {here}")
            for _ in range(300):
                with open(os.path.join(home, "app.log"), encoding="utf-8", errors="replace") as log:
                    if "is not of the size the console said" in log.read():
                        break
                assert not os.path.exists(os.path.join(here, "copied.pkg")), "taken as it came"
                time.sleep(0.1)
            assert not any(name.startswith("copied.pkg") for name in os.listdir(here)), os.listdir(here)
            # Asked for again it comes whole, of the size that the console says now.
            app.ask(f"copy {CONSOLES['B']} {len(bytes_of_it) + 1} /data/games/copied.pkg {here}")
            app.wait("it is taken as it is there now", lambda seen: os.path.exists(os.path.join(here, "copied.pkg")))
            with open(os.path.join(here, "copied.pkg"), "rb") as copied:
                assert copied.read() == bytes_of_it, "not what is there"  # in the first one, still the console in use
            os.remove(os.path.join(here, "copied.pkg"))
            app.quit()
            os.remove(os.path.join(config, "queues.json"))
            app = App(arguments.gui, home)
            app.use("A")
            app.wait("it answers", ready)
            app.ask(f"copy {CONSOLES['B']} {len(bytes_of_it)} /data/games/copied.pkg {here}")
            app.wait("the copy started", lambda seen: os.path.exists(os.path.join(here, "copied.pkg.part")))
            app.quit()
            assert not os.path.exists(os.path.join(here, "copied.pkg")), "it was over too soon to be cut short"
            for process in mocks.values():
                process.kill()
                process.wait()
            CONSOLES["A"], CONSOLES["B"] = CONSOLES["B"], CONSOLES["A"]
            who_answers()
            for letter, address in CONSOLES.items():
                turn_on(letter, address)
            app = App(arguments.gui, home)
            app.wait("the app finds each where it is now", lambda seen: all(
                seen["saved"][NAMES[letter]] == address for letter, address in CONSOLES.items()), 90)
            app.ask("go-on copied")
            app.wait("it goes on from the first, and installs on the second",
                     lambda seen: seen["inUse"] == CONSOLES["A"] and states(seen).get("B-copied") == "completed", 60)
            with open(os.path.join(here, "copied.pkg"), "rb") as copied:
                assert copied.read() == bytes_of_it, "part of it is of the other console"
            app.quit()
            nothing_strayed("the copy")
            print("[ok]   a copy cut short goes on between the two consoles it was asked for, wherever they are", flush=True)

            # The first one is off the list by then, and the second has its address: the rest of the file is not that one's.
            os.remove(os.path.join(here, "copied.pkg"))
            app = App(arguments.gui, home)
            app.use("A")
            app.wait("it answers", ready)
            app.ask(f"copy {CONSOLES['B']} {len(bytes_of_it)} /data/games/copied.pkg {here}")
            app.wait("the copy started", lambda seen: os.path.exists(os.path.join(here, "copied.pkg.part")))
            app.quit()
            half = os.path.getsize(os.path.join(here, "copied.pkg.part"))
            for process in mocks.values():
                process.kill()
                process.wait()
            CONSOLES["B"] = CONSOLES["A"]
            settings("B", "B")
            who_answers()
            turn_on("B", CONSOLES["B"])
            app = App(arguments.gui, home)
            app.wait("it answers", ready)
            app.ask("go-on copied")
            for _ in range(100):
                with open(os.path.join(config, "orbislink.log"), encoding="utf-8", errors="replace") as log:
                    if '"copied" was not copied' in log.read():
                        break
                time.sleep(0.1)
            else:
                raise AssertionError("it was not refused")
            assert os.path.getsize(os.path.join(here, "copied.pkg.part")) == half
            app.quit()
            print("[ok]   a copy whose console is off the list does not go on from who has its address", flush=True)

            # The only console is replaced by a new one, at the same address: nothing goes there until its owner says it is theirs.
            def who(address: str, host_id: str) -> None:
                with open(os.path.join(config, "who-answers.json"), "w", encoding="utf-8") as out:
                    json.dump({address: host_id}, out)

            settings("B", "B")
            who(CONSOLES["B"], "02005E1000CC")
            app = App(arguments.gui, home)
            app.wait("it answers", ready)
            app.ask(f"send {package('B', 'new')}")
            app.wait("it waits, and says what to do", lambda seen: "new console" in seen["said"] and states(seen).get("B-new") == "pending")
            app.ask(f"move {CONSOLES['B']} {CONSOLES['B']}")
            app.wait("saved in the list: it goes", lambda seen: states(seen).get("B-new") == "completed")
            # And another one, whose address is typed in the settings, while the queues cannot be saved: they stay as they are.
            mocks["B"].kill()
            mocks["B"].wait()
            CONSOLES["B"] = "127.0.0.4"
            turn_on("B", CONSOLES["B"])
            who(CONSOLES["B"], "02005E1000DD")
            os.mkdir(os.path.join(config, "queues.json.tmp"))
            app.ask("set consoleAddress " + CONSOLES["B"])
            app.wait("it answers", ready)
            os.rmdir(os.path.join(config, "queues.json.tmp"))
            assert states(app.seen).get("B-new") == "completed", "the queue went back to what the file had"
            app.ask(f"send {package('B', 'newer')}")
            app.wait("it goes there", lambda seen: states(seen).get("B-newer") == "completed")
            print("[ok]   a console in the place of the only one gets its jobs once its owner says so", flush=True)

            # It stops answering in the middle of a job: the app still closes, and the job goes on the next time.
            app.ask(f"send {package('B', 'mute', 30)}")
            app.wait("under way", lambda seen: states(seen).get("B-mute") == "sending")
            mocks["B"].send_signal(signal.SIGSTOP)
            since = time.monotonic()
            app.quit()
            took = time.monotonic() - since
            mocks["B"].send_signal(signal.SIGCONT)
            assert took < 14, f"closing took {took:.0f} s"
            app = App(arguments.gui, home)
            app.wait("it goes on", lambda seen: states(seen).get("B-mute") == "completed", 60)
            print("[ok]   a console that stops answering does not keep the app from closing", flush=True)
            app.quit()

            # An update from a Store takes the old version off first. While it is downloaded the console gets another version, or
            # leaves the list: then nothing is taken off.
            stored, title = package("A", "stored"), asked["A"][-1]
            fresh, other = package("A", "fresh"), asked["A"][-1]
            base = f"http://127.0.0.1:{shop.server_port}"
            database = os.path.join(home, "store.db")
            with sqlite3.connect(database) as made:
                made.execute("CREATE TABLE homebrews (pid, id, name, desc, image, package, version, Size, apptype, pv, md5)")
                made.execute("INSERT INTO homebrews VALUES (1, ?, 'A-stored', '', '', ?, '1.02', '1 MB', 'hb game', '5.05', '')",
                             (title, base + "/package"))
                made.execute("INSERT INTO homebrews VALUES (2, ?, 'A-fresh', '', '', ?, '1.00', '1 MB', 'hb game', '5.05', '')",
                             (other, base + "/package2"))
            made.close()
            served.update({"/store.db": database, "/package": stored, "/package2": fresh})
            older = os.path.join(home, "A-older.pkg")
            with open(older, "wb") as out:
                out.write(make_test_pkg.build_pkg(f"UP0001-{title}_00-ORBISLINKTEST001", "A-older", "gd", "01.00", 100000))
            CONSOLES["A"] = "127.0.0.2"
            turn_on("A", CONSOLES["A"])
            who_answers()
            settings("A", "A", "B")
            with open(os.path.join(config, "settings.json"), encoding="utf-8") as before:
                kept = json.load(before)
            kept["store_local_folder"] = os.path.join(home, "from-store")
            kept["stores"] = [{"name": "Loja", "url": base, "kind": "hb-store"}] + [
                {"name": name, "url": url, "kind": kind, "enabled": False} for name, url, kind in (
                    ("homebrew.page", "https://homebrew.page/api/v1/", "catalog"), ("PKG-Zone", "https://api.pkg-zone.com", "hb-store"))]
            with open(os.path.join(config, "settings.json"), "w", encoding="utf-8") as out:
                json.dump(kept, out)

            def on_console(version: str, disk: str = "") -> None:
                shutil.rmtree(os.path.join(home, "A", "system_data/priv/appmeta"), ignore_errors=True)
                for folder, name, content in (
                        (f"user/app/{title}", "app.pkg", b"what was there"),
                        (f"system_data/priv/appmeta/{disk}{title}", "param.sfo",
                         make_test_pkg.build_sfo({"APP_VER": version, "CATEGORY": "gd", "TITLE": "A-stored", "TITLE_ID": title,
                                                  "VERSION": "01.00"}))):
                    os.makedirs(os.path.join(home, "A", folder), exist_ok=True)
                    with open(os.path.join(home, "A", folder, name), "wb") as out:
                        out.write(content)

            def still_there() -> bool:
                path = os.path.join(home, "A", "user", "app", title, "app.pkg")
                if not os.path.exists(path):
                    return False
                with open(path, "rb") as now:
                    return now.read() == b"what was there"

            def forget() -> None:
                app.ask("forget " + CONSOLES["A"])
                app.wait("it is off the list", lambda seen: CONSOLES["A"] not in seen["saved"].values())

            app = App(arguments.gui, home)
            app.wait("it answers", ready)
            app.ask("install " + older)
            app.wait("the older one is there", lambda seen: states(seen).get("A-older") == "completed")
            for version, disk, meanwhile, said in (("01.00", "", lambda: on_console("01.05"), "01.05"),
                                                   ("01.01", "", forget, "list"),
                                                   ("01.01", "external/", lambda: None, "")):
                if CONSOLES["A"] not in app.seen["saved"].values():
                    app.quit()
                    with open(os.path.join(config, "settings.json"), "w", encoding="utf-8") as out:
                        json.dump(kept, out)
                    app = App(arguments.gui, home)
                    app.wait("it answers", ready)
                on_console(version, disk)
                app.ask("store")
                app.wait("the store and what is installed are read", lambda seen: seen["store"].get(title) == version)
                asked_for.clear()
                go_on.clear()
                app.ask("get " + title)
                app.wait("it is being downloaded", lambda seen: seen["getting"] == title and asked_for.is_set())
                meanwhile()
                go_on.set()
                app.wait("it is over", lambda seen: seen["getting"] == "")
                if said:
                    app.wait("why nothing was done", lambda seen: "nothing was changed" in seen["said"] and said in seen["said"])
                    assert still_there() and "A-stored" not in states(app.seen), said
                else:
                    app.wait("the new one took its place", lambda seen: states(seen).get("A-stored") == "completed")
                    assert not still_there()
            # One that is not there takes nothing off: it goes to its console, wherever that is by then.
            asked_for.clear()
            go_on.clear()
            app.ask("get " + other)
            app.wait("it is being downloaded", lambda seen: seen["getting"] == other and asked_for.is_set())
            mocks["A"].kill()
            mocks["A"].wait()
            was, CONSOLES["A"] = CONSOLES["A"], "127.0.0.7"
            turn_on("A", CONSOLES["A"])
            who_answers()
            app.ask(f"move {was} {CONSOLES['A']}")
            app.wait("it answers there", lambda seen: CONSOLES["A"] in seen["saved"].values() and ready(seen))
            go_on.set()
            app.wait("installed there", lambda seen: states(seen).get("A-fresh") == "completed")
            nothing_strayed("the store")
            print("[ok]   an update from a store takes nothing off a console that is not as it was", flush=True)

            # A question that waited, for a console no longer in the list by then: it is not asked.
            for letter in "AB":
                app.use(letter)
                app.wait("it answers", ready)
                app.ask("send " + package(letter, "asked", 1))
                app.wait("it is there", lambda seen: f"{letter}-asked.pkg" in on_disk(letter) and not seen["busy"])
            for letter in "AB":
                app.use(letter)
                app.ask("send " + package(letter, "asked", 1))
                app.wait("it asks about the first", lambda seen: seen["asked"] == "A-asked-1.pkg")
            app.wait("and the other is looked at", lambda seen: "already on the console" in seen["status"])
            app.use("A")
            app.ask("forget " + CONSOLES["B"])
            app.ask("answer skip")
            app.wait("it says why", lambda seen: "no longer in the list" in seen["said"] or seen["asked"].startswith("B-"))
            assert not app.seen["asked"], "asked about a console that is not in the list"
            print("[ok]   a question that waited is not asked once its console left the list", flush=True)

            # A console learned to be another type has another usual FTP port: the one that answers is still found, and kept.
            app.quit()
            relay = socket.create_server((CONSOLES["A"], 1337))
            threading.Thread(target=relay_to, args=(relay, (CONSOLES["A"], ports["A"][0])), daemon=True).start()
            settings("A", "A", "B")
            with open(os.path.join(config, "settings.json"), encoding="utf-8") as before:
                kept = json.load(before)
            kept["consoles"][0].update(type="ps5", ftp_port=0)
            with open(os.path.join(config, "settings.json"), "w", encoding="utf-8") as out:
                json.dump(kept, out)
            app = App(arguments.gui, home)
            app.wait("its FTP answers, where a PS5's is", lambda seen: seen["ftp"])
            app.ask(f"move {CONSOLES['A']} {CONSOLES['A']}")

            def port_kept() -> int:
                with open(os.path.join(config, "settings.json"), encoding="utf-8") as saved:
                    return next(console.get("ftp_port", 0) for console in json.load(saved)["consoles"] if console["address"] == CONSOLES["A"])

            def is_kept(port: int) -> None:
                until = time.monotonic() + 20
                while port_kept() != port:
                    assert time.monotonic() < until, f"the port that answers was not kept: {port_kept()}, and not {port}"
                    app.ask("check")
                    time.sleep(1)

            is_kept(1337)
            # Nor is one taken for typed because the settings, saved with something else, leave out a port that is the usual one.
            app.quit()
            kept["consoles"][0].update(ftp_port=1337)
            with open(os.path.join(config, "settings.json"), "w", encoding="utf-8") as out:
                json.dump(kept, out)
            app = App(arguments.gui, home)
            app.wait("its FTP answers", lambda seen: seen["ftp"])
            app.ask("set checkAlreadyInstalled true")
            is_kept(0)
            relay.shutdown(socket.SHUT_RDWR)
            relay = socket.create_server((CONSOLES["A"], 2121))
            threading.Thread(target=relay_to, args=(relay, (CONSOLES["A"], ports["A"][0])), daemon=True).start()
            is_kept(2121)
            print("[ok]   a console of another type than it was saved with keeps the FTP port that answers", flush=True)
            # Another address typed in the settings may be another console: what was chosen for NOVA on the first does not go with it.
            app.quit()
            kept["consoles"][0].update(nova_notices=True, nova_notices_asked=True, nova_disk_space=True, nova_disk_space_runs=True)
            with open(os.path.join(config, "settings.json"), "w", encoding="utf-8") as out:
                json.dump(kept, out)
            app = App(arguments.gui, home)
            app.ask("set consoleAddress 127.0.0.3")
            app.wait("the address is another", lambda seen: seen["saved"][NAMES["A"]] == "127.0.0.3")
            app.quit()
            with open(os.path.join(config, "settings.json"), encoding="utf-8") as saved:
                left = [key for console in json.load(saved)["consoles"] if console["address"] == "127.0.0.3"
                        for key in console if key.startswith("nova_")]
            assert not left, f"another console, with the first one's choices for NOVA: {left}"
            print("[ok]   another address typed in the settings does not take NOVA's choices along", flush=True)
        except Exception:
            with open(os.path.join(config, "orbislink.log"), encoding="utf-8", errors="replace") as log:
                print("".join(log.readlines()[-60:]), file=sys.stderr)
            raise
        finally:
            app.kill()
            for process in mocks.values():
                process.kill()
                process.wait()
    return 0


if __name__ == "__main__":
    sys.exit(main())
