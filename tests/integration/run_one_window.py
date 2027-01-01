#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""One window at a time for the same settings: a second one asks the first to come to the front and closes; one that crashed, was
killed, is closing or never had a window to show never stops the next; one that does not answer is said so; and other settings are
another app."""

from __future__ import annotations

import argparse
import json
import os
import signal
import subprocess
import sys
import tempfile
import time

from run_integration import child_env, free_port


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--gui", required=True)
    arguments = parser.parse_args()

    # Not in a long TMPDIR: where a socket's path has no room, the windows meet in the temporary folder, and here each has its own.
    with tempfile.TemporaryDirectory(prefix="orbislink-window-", dir=None if os.name == "nt" else "/tmp") as home:
        opened: list[subprocess.Popen] = []

        def launch(who: str = "one", draws: bool = True) -> subprocess.Popen:
            folder = os.path.join(home, who, "config", "orbislink")
            if not os.path.isdir(folder):
                os.makedirs(folder)
                with open(os.path.join(folder, "settings.json"), "w", encoding="utf-8") as out:
                    json.dump({"check_for_updates": False, "first_run_done": True, "http_port": free_port()}, out)
            config = os.path.join(home, who, "config")
            # Each with its own temporary folder, as one opened from a terminal may have: only the settings say which app it is.
            temporary = os.path.join(home, f"tmp{len(opened)}")
            os.makedirs(temporary, exist_ok=True)
            environment = child_env() | ({"APPDATA": config, "QT_FORCE_STDERR_LOGGING": "1"} if os.name == "nt" else
                                         {"QT_QPA_PLATFORM": "offscreen", "HOME": os.path.join(home, who),
                                          "XDG_CONFIG_HOME": config, "TMPDIR": temporary})
            if not draws:  # the graphics card's way, and there is none
                environment |= {"QT_QUICK_BACKEND": "rhi"}
            with open(os.path.join(home, f"{len(opened)}.log"), "wb") as log:
                process = subprocess.Popen([arguments.gui] + (["--software"] if draws else []), stdout=subprocess.DEVNULL, stderr=log,
                                           env=environment)
            opened.append(process)
            return process

        def said(process: subprocess.Popen, text: str, seconds: float = 20) -> None:
            path = os.path.join(home, f"{opened.index(process)}.log")
            end = time.monotonic() + seconds
            while time.monotonic() < end:
                with open(path, encoding="utf-8", errors="replace") as log:
                    if text in log.read():
                        return
                time.sleep(0.1)
            with open(path, encoding="utf-8", errors="replace") as log:
                raise AssertionError(f"'{text}' was not said in {seconds:.0f} s (ended: {process.poll()}):\n{log.read()[-2000:]}")

        ready = "Services: periodic check"
        try:
            first = launch()
            said(first, ready)
            second = launch()
            assert second.wait(20) == 0
            said(second, "already open")
            said(first, "this window comes to the front")
            assert first.poll() is None
            print("[ok]   the second one closes, and the first comes to the front", flush=True)

            other = launch("another")
            said(other, ready)
            assert other.poll() is None and first.poll() is None
            other.terminate()
            print("[ok]   other settings are another app", flush=True)

            # A PC where nothing can be drawn: the app says to open the compatibility mode, and is still running when it is.
            if os.name != "nt":
                blind = launch("blind", draws=False)
                said(blind, "--software option", 30)
                compatible = launch("blind")
                said(compatible, ready)
                assert blind.wait(20) == 0 and compatible.poll() is None
                said(blind, "never had a window")
                compatible.terminate()
                print("[ok]   one that never had a window gives its place to the compatibility mode", flush=True)

            # Two at the same moment, while the first is still opening.
            first.kill()
            first.wait()
            pair = [launch(), launch()]
            end = time.monotonic() + 30
            while time.monotonic() < end and all(process.poll() is None for process in pair):
                time.sleep(0.1)
            alive = [process for process in pair if process.poll() is None]
            assert len(alive) == 1, "both, or none, are open"
            said(alive[0], ready)
            print("[ok]   the one before was killed: the next opens, and of two at once only one stays", flush=True)

            if os.name == "nt":  # no signals there to close one gently or to stop it
                return 0

            # Closing: it answers nobody, and the next one waits for it. Also when it is so busy that it hears of both at once.
            alive[0].send_signal(signal.SIGSTOP)
            alive[0].send_signal(signal.SIGTERM)
            after = launch()
            time.sleep(2)
            alive[0].send_signal(signal.SIGCONT)
            said(after, ready)
            assert alive[0].wait(20) == 0
            print("[ok]   opened again while the one before closes: it opens", flush=True)

            # Stopped, it does not answer; the next one waits, and opens as soon as that one is gone.
            after.send_signal(signal.SIGSTOP)
            waiting = launch()
            time.sleep(4)
            assert waiting.poll() is None
            after.kill()
            said(waiting, ready)
            print("[ok]   one that does not answer is waited for", flush=True)
            waiting.send_signal(signal.SIGSTOP)
            last = launch()
            assert last.wait(40) == 1
            said(last, "does not answer")
            print("[ok]   and in the end it says so, instead of opening a second one", flush=True)
        finally:
            for process in opened:
                process.kill()
                process.wait()
    return 0


if __name__ == "__main__":
    sys.exit(main())
