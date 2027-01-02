#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""A package sent to a PS5 with nexHEN and installed from there: the app says that it is installed, and deletes the copy on the
console, only once the console says that this install ended; the one that a conversion left on this PC goes then too, or once the
console goes on by itself with its own. Also
when the console refuses a path of its own disk (0x80B2150F) after it queued it, when nexHEN stops following what the console
goes on with, and when the person cancels it or closes the app half way. And nexHEN's list in the app: what others gave it, and
of this app's what no card tells."""

import argparse
import json
import os
import signal
import subprocess
import sys
import tempfile
import time
import urllib.request

from run_consoles import App
from run_integration import child_env, free_port, make_test_pkg

GOES_ON = "The console is installing it: follow it in its notifications."
OTHER = "/data/not-from-this-app.pkg"
HELD = -1


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--gui", required=True)
    parser.add_argument("--mock", required=True)
    arguments = parser.parse_args()
    # How long the console takes (HELD: until the test lets it end), and, the last two, which copies stay, its own and this PC's.
    for how, paths, seconds, ends, there, here in (
            ("installed from where it was put", "install", 0, "Installation complete.", False, False),
            ("refused by its path, installed from this PC", "refuse", 0, "Installation complete.", False, False),
            ("refused by its path, handed to the console from this PC", "refuse-hand-over", 0, GOES_ON, False, True),
            ("handed to the console, which goes on", "hand-over", 4, GOES_ON, True, False),
            ("no longer followed by nexHEN, the console goes on", "no-progress", 4, GOES_ON, True, False),
            ("cancelled", "install", HELD, "Cancelled by the user.", True, True),
            ("cancelled while nexHEN does not answer", "install", HELD, "The console stopped answering", True, True),
            ("the app closed half way", "install", HELD, "Installation complete.", False, False),
            ("failed while the app was closed", "fail", HELD, "nexHEN could not install the package: Install failed: not enough space",
             True, True)):
        refused = paths.startswith("refuse")
        with tempfile.TemporaryDirectory() as home:
            root, config = os.path.join(home, "console"), os.path.join(home, "config", "orbislink")
            made = os.path.join(home, "made")
            for folder in (root, config, made):
                os.makedirs(folder)
            package = os.path.join(made, "game.pkg")
            with open(package, "wb") as out:
                out.write(make_test_pkg.build_pkg("UP0001-SLES00001_00-ORBISLINKTEST001", "A disc", "gd", "01.00", 300000))
            hold = os.path.join(home, "hold")
            if seconds == HELD:
                open(hold, "w", encoding="utf-8").close()
            heard_in = os.path.join(home, "console.out")
            with open(heard_in, "w", encoding="utf-8") as out:
                mock = subprocess.Popen(
                    [sys.executable, arguments.mock, "--ftp-port", str(free_port()), "--api-port", str(free_port()), "--root", root,
                     "--ftp-greeting", "220 ready", "--print-ports", "--nexhen", "--paths", paths, "--install-seconds", str(seconds),
                     "--install-hold", hold],
                    stdout=out, text=True, encoding="utf-8", env=child_env())

            def heard(words: str = "", wait: float = 0) -> str:
                end = time.monotonic() + wait
                while True:
                    with open(heard_in, encoding="utf-8") as said:
                        text = said.read()
                    if words in text or time.monotonic() > end:
                        return text
                    time.sleep(0.05)

            def given() -> str:
                asked = heard().split("nexHEN: asked for ")[1].splitlines()[0]
                assert asked.startswith("/user/data/"), asked  # the PS5's name for /data
                return asked

            def another_asks(target: str) -> None:
                urllib.request.urlopen(urllib.request.Request(f"http://127.0.0.1:{ports['api_port']}/api/install",
                                                              json.dumps({"target": target}).encode()), timeout=10).close()

            def listed(what: str, targets: list) -> None:
                """nexHEN's list, asked for every 2 s as the window does: a read before the console is known again is empty."""
                end = time.monotonic() + 40
                while True:
                    app.ask("nexhen")
                    try:
                        return app.wait(what, lambda seen: seen["nexHen"] == targets, 2)
                    except AssertionError:
                        if time.monotonic() > end:
                            raise

            app = None
            try:
                ports = json.loads(heard("\n", 20).splitlines()[0])
                with open(os.path.join(config, "settings.json"), "w", encoding="utf-8") as out:
                    json.dump({"check_for_updates": False, "first_run_done": True, "stable_channel_defaulted": True,
                               "console_name": "PS5", "console_address": "127.0.0.1", "install_after_upload": True,
                               "delete_from_console_after_install": True, "convert_output_folder": made,
                               "http_port": free_port(), "http_bind_address": "127.0.0.1",
                               "consoles": [{"name": "PS5", "address": "127.0.0.1", "type": "ps5",
                                             "ftp_port": ports["ftp_port"], "installer_port": ports["api_port"]}]}, out)
                # As a conversion left it: made here, and on its way to the console.
                with open(os.path.join(config, "conversions.json"), "w", encoding="utf-8") as out:
                    json.dump([{"title": "A disc", "platform": "ps2", "path": "/not/there.iso", "install": True,
                                "pkgPath": package, "packages": {package: ""}}], out)
                with open(os.path.join(config, "queue.json"), "w", encoding="utf-8") as out:
                    json.dump({"tasks": [{"id": "q1", "local_path": package, "mode": "ftp", "state": "pending",
                                          "title": "A disc", "title_id": "SLES00001", "category": "gd", "install_after": True,
                                          "delete_after_install": True, "total_bytes": os.path.getsize(package)}]}, out)
                app = App(arguments.gui, home)
                if seconds == HELD:
                    app.wait("it is being installed", lambda seen: any(job["state"] == "installing" for job in seen["jobs"]))
                    assert " begun\n" in heard(" begun\n", 20), heard()
                    if how == "cancelled":
                        app.ask("cancel A disc")
                    elif how.startswith("cancelled"):
                        mock.send_signal(signal.SIGSTOP)
                        time.sleep(1.5)
                        app.ask("cancel A disc")
                        app.wait("it ends", lambda seen: all(job["state"] != "installing" for job in seen["jobs"]))
                        mock.send_signal(signal.SIGCONT)
                        app.ask("check")
                        # The console goes on, and only there can it be stopped.
                        listed("nexHEN's list has it", [given()])
                        os.remove(hold)
                    else:
                        app.quit()
                        assert os.path.exists(package), "the package went with the app"
                        assert heard().endswith(" begun\n"), heard()
                        os.remove(hold)
                        if paths == "fail":
                            assert " failed\n" in heard(" failed\n", 10), heard()
                            time.sleep(1.5)  # nexHEN's next look
                        app = App(arguments.gui, home)
                app.wait("it ends", lambda seen: seen["jobs"] and not seen["busy"]
                         and all(job["state"] != "installing" for job in seen["jobs"]))
                assert len(app.seen["jobs"]) == 2, app.seen["jobs"]
                assert app.seen["jobs"][0]["message"].startswith(ends), app.seen["jobs"]
                end = "cancelled" if how == "cancelled" else "failed" if paths == "fail" else "installed"
                if not refused:
                    heard("console: ", 20)
                text = heard()
                if how == "installed from where it was put":  # nexHEN's list shows what others gave it, not this app's again
                    with open(os.path.join(root, OTHER.lstrip("/")), "wb") as out:
                        out.write(make_test_pkg.build_pkg("UP0001-SLES00002_00-ORBISLINKTEST002", "Another", "gd", "01.00", 3000))
                    others = [OTHER, given()]  # the same path too, when another asks for it
                    for target in others:
                        another_asks(target)
                    listed("only the others' are in nexHEN's list", others)
                    app.ask("install-there " + OTHER)
                    app.wait("another ends", lambda seen: len(seen["jobs"]) == 3 and not seen["busy"])
                    time.sleep(2.5)  # it is read every 2 s
                    app.wait("and they stay so", lambda seen: seen["nexHen"] == others)
                    with open(os.path.join(root, OTHER.lstrip("/")), "r+b") as cut:  # its copy to the console stopped
                        cut.truncate(os.path.getsize(cut.name) // 2)
                    asked = heard().count("nexHEN: asked for ")
                    app.ask("install-there " + OTHER)
                    app.wait("it is refused", lambda seen: "it is not all there" in seen["status"])
                    assert heard().count("nexHEN: asked for ") == asked, heard()
                if how == "refused by its path, installed from this PC":  # this PC's address may change
                    app.ask(f"set httpPort {free_port()}")
                    app.quit()
                    app = App(arguments.gui, home)
                    app.wait("it answers again", lambda seen: seen["installer"])
                    another_asks(OTHER)
                    listed("only the other's is in nexHEN's list", [OTHER])
                if paths == "fail":
                    another_asks(OTHER)
                    listed("what the card tells is not in nexHEN's list", [OTHER])
                assert "queued" not in app.seen["status"], app.seen["status"]
                app.quit()
                app = None
            finally:
                if app:
                    app.kill()
                mock.terminate()
                mock.wait(timeout=10)
            left = [name for _, _, files in os.walk(os.path.join(root, "data", "orbislink")) for name in files if name.endswith(".pkg")]
            assert text.count("nexHEN: asked for") == 1 and ("Installer: asked for" in text) == refused, text
            assert ("refused" in text) == refused, text
            assert refused or (f" {end}\n" in text and "went while" not in text), text
            assert bool(left) == there, left
            assert os.path.exists(package) == here, "the package on this PC"
            print(f"[ok]   {how}", flush=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
