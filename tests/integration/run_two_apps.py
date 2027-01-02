#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""Two computers on one console at the same time: each sees what the other is doing there, and the same game is not sent twice.

Two copies of the app, each with its own settings and its own identifier, against one fake console (orbislink-gui
--selftest-ask). What counts is what each queue says and how many times the console's installer was asked.
"""

from __future__ import annotations

import argparse
import functools
import glob
import importlib.util
import json
import os
import shutil
import sys
import tempfile
import time

from run_enablers import Console

ROWS = ("app.queue.rows.map(function (row) {"
        " return { id: row.taskId, title: row.titleId, state: row.state, held: !!row.heldByOther, said: row.message || '' } })")


def rows(console: Console, wanted, seconds: float = 40) -> dict[str, dict]:
    return {row["title"]: row for row in console.until(ROWS, lambda now: wanted({row["title"]: row for row in now}), seconds)}


def activity(console: Console) -> list[dict]:
    files = glob.glob(os.path.join(console.data, "orbislink", "activity", "*.json"))
    return [json.load(open(path, encoding="utf-8")) for path in files]


def one_game_from_two(start, packages: dict[str, str]) -> None:
    # Slow, so that the first is still at it when the second asks.
    with start({}, "--slow", "4", kind="ps4") as first, start({}, kind="ps4", beside=first) as second:
        for app in (first, second):
            app.until("app.ftpState", lambda state: state == "available")
        assert not activity(first), "nothing is written by an app that does nothing"
        first.ask(f"(app.addPaths([{json.dumps(packages['CUSA00001'])}], 0), 0)")
        rows(first, lambda now: now.get("CUSA00001", {}).get("state") in ("sending", "installing"))

        # The same game waits and says who is at it; another one does not.
        second.ask(f"(app.addPaths([{json.dumps(packages['CUSA00001'])}, {json.dumps(packages['CUSA00002'])}], 0), 0)")
        now = rows(second, lambda now: now.get("CUSA00001", {}).get("held"))
        assert now["CUSA00001"]["said"].startswith("Another PC is working on this game"), now
        seen = second.until("app.otherDevices", lambda jobs: len(jobs) == 1)[0]
        assert (seen["titleId"], seen["who"], seen["silent"]) == ("CUSA00001", "pc", False), seen
        kept = activity(first)
        assert len({one["by"] for one in kept}) == 2 and all("CUSA00001" in [job["titleId"] for job in one["jobs"]] for one in kept), kept
        now = rows(second, lambda now: now["CUSA00002"]["state"] == "completed", 60)
        assert now["CUSA00001"]["held"], now

        # Once it is there, it is not sent again by itself: the person says so, and then it goes.
        rows(first, lambda now: now["CUSA00001"]["state"] == "completed", 90)
        now = rows(second, lambda now: "installed this game" in now["CUSA00001"]["said"], 60)
        assert now["CUSA00001"]["held"], now
        second.until("app.otherDevices", lambda jobs: not jobs, 60)
        assert second.ask(f"(app.goOverOther('{now['CUSA00001']['id']}'), 0)") == 0
        rows(second, lambda now: now["CUSA00001"]["state"] == "completed", 90)
    print("One game from two computers: passed")


def what_another_does_goes_with_its_console(start, taken: bool) -> None:
    job = {"id": f"{1:016x}", "op": "install_pkg", "from": "tv", "state": "sending", "title": "Vulcan Run", "titleId": "CUSA00001",
           "percent": 42, "bytes": 400000, "paths": [], "target": ""}
    said = {"format": 1, "by": "aaaaaaaa", "run": "00000001", "count": 1, "more": 0, "jobs": [job], "history": []}
    with start({"orbislink/activity/aaaaaaaa.json": json.dumps(said).encode()}, kind="ps4", others={"Other": "127.0.0.2"}, cut=True) as app:
        app.until("app.otherDevices", lambda jobs: len(jobs) == 1)
        used = app.ask("app.consoleAddress")
        app.ask("(app.selectConsole('127.0.0.2'), 0)")
        assert [job["console"] for job in app.ask("app.otherDevices")] != [""], "said of the console in use now"
        # The file is gone, so no reading will ever say that this is over.
        shutil.rmtree(os.path.join(app.data, "orbislink"))
        if taken:
            app.ask(f"(app.removeConsole('{used}'), 0)")
        else:  # its post is made anew
            app.ask(f"(app.selectConsole('{used}'), 0)")
        app.until("app.otherDevices", lambda jobs: not jobs, 3)
        if taken:  # and nobody speaks to it any more
            time.sleep(2)
            heard = app.cut.heard
            time.sleep(7)
            assert app.cut.heard == heard, app.cut.heard - heard
    print(f"What another device did, with its console {'taken away' if taken else 'used again'}: passed")


def a_console_that_takes_one_connection(start) -> None:
    """What the app says there uses a connection of its own, and the files come first."""
    with start({}, "--ftp-connections", "1", kind="ps4") as app:
        app.until("app.ftpState", lambda state: state == "available")
        time.sleep(4)  # what it looked at there is over by then
        files = []
        for name in ("one.bin", "two.bin"):
            files.append(os.path.join(app.folder.name, name))
            with open(files[-1], "wb") as out:
                out.write(b"x" * 3_000_000)
        app.ask(f"(app.addPaths({json.dumps(files)}, 1, '/data/'), 0)")
        states = "app.queue.rows.map(function (row) { return row.state + ': ' + row.message })"
        app.until(states, lambda now: len(now) == 2 and all(one.startswith("completed") for one in now), 30)
        assert all(os.path.getsize(os.path.join(app.data, name)) == 3_000_000 for name in ("one.bin", "two.bin"))
    print("A console that takes one connection at a time: passed")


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
    with tempfile.TemporaryDirectory(prefix="orbislink-two-apps-") as folder:
        packages = {}
        for title_id, title, size in (("CUSA00001", "Vulcan Run", 400000), ("CUSA00002", "Sea of Wind", 30000)):
            packages[title_id] = os.path.join(folder, title_id + ".pkg")
            with open(packages[title_id], "wb") as out:
                out.write(maker.build_pkg(f"UP0000-{title_id}_00-GAME000000000000", title, "gd", "01.00", size))
        start = functools.partial(Console, arguments)
        for taken in (True, False):
            what_another_does_goes_with_its_console(start, taken)
        a_console_that_takes_one_connection(start)
        one_game_from_two(start, packages)
    return 0


if __name__ == "__main__":
    sys.exit(main())
