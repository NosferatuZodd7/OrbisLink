#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""Pairs orbislink-cli with NOVA-HEN's nova-bridge-host (simulated platform).

The host Bridge prints the pairing code on stdout, standing in for the
console screen. Nothing here touches a real PS4 or PS5.
"""

from __future__ import annotations

import argparse
import json
import os
import queue
import re
import stat
import subprocess
import sys
import tempfile
import threading
import time


def start_bridge(bridge: str, data_dir: str, *more: str) -> tuple[subprocess.Popen, "queue.Queue[str]", int]:
    process = subprocess.Popen([bridge, "--port", "0", "--data-dir", data_dir, *more],
                               stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True)
    lines: "queue.Queue[str]" = queue.Queue()
    threading.Thread(target=lambda: [lines.put(line) for line in process.stdout], daemon=True).start()
    port = int(wait_for(lines, r"listening on port (\d+)").group(1))
    return process, lines, port


def wait_for(lines: "queue.Queue[str]", pattern: str, timeout: float = 10.0) -> re.Match:
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        try:
            match = re.search(pattern, lines.get(timeout=0.2))
        except queue.Empty:
            continue
        if match:
            return match
    raise TimeoutError("the Bridge never printed " + pattern)


def stop_bridge(process: subprocess.Popen) -> None:
    process.terminate()
    try:
        process.wait(timeout=5)
    except subprocess.TimeoutExpired:
        process.kill()


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--cli", required=True)
    parser.add_argument("--bridge", required=True)
    args = parser.parse_args()
    failures: list[str] = []

    def check(condition: bool, description: str) -> None:
        print(("[ok]   " if condition else "[FAIL] ") + description, flush=True)
        if not condition:
            failures.append(description)

    with tempfile.TemporaryDirectory() as scratch:
        store = os.path.join(scratch, "nova-devices.json")
        bridge, lines, port = start_bridge(args.bridge, os.path.join(scratch, "bridge-data"))
        try:
            common = ["--host", "127.0.0.1", "--nova-port", str(port), "--nova-store", store]

            before = subprocess.run([args.cli, "nova-status"] + common, capture_output=True, text=True, timeout=20)
            check(before.returncode == 1 and "not paired" in before.stderr, "nova-status before pairing says not paired")

            pair = subprocess.Popen([args.cli, "nova-pair"] + common, stdin=subprocess.PIPE,
                                    stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
            code = wait_for(lines, r"PAIRING CODE for '[^']*': (\d{6})").group(1)
            wrong = "000000" if code != "000000" else "111111"
            out, err = pair.communicate(wrong + "\n" + code + "\n", timeout=20)
            check("UNAUTHENTICATED" in err, "a wrong code is refused and the CLI asks again")
            check(pair.returncode == 0 and "Paired as device" in out, "the right code pairs")
            check("MANAGE_JOBS" in out and "ADMIN_OPERATIONS" not in out,
                  "the desktop grant has MANAGE_JOBS and no ADMIN_OPERATIONS")

            with open(store, encoding="utf-8") as handle:
                saved = json.load(handle)
            secret = saved[0]["device_secret"] if saved else ""
            check(len(saved) == 1 and saved[0]["address"] == "127.0.0.1" and len(secret) == 64,
                  "the pairing is stored for this console")
            check(secret not in out + err, "the device secret is never printed")
            if os.name != "nt":
                check(stat.S_IMODE(os.stat(store).st_mode) == 0o600, "the store is readable by its owner only")

            status = subprocess.run([args.cli, "nova-status"] + common, capture_output=True, text=True, timeout=20)
            check(status.returncode == 0 and "NOVA Bridge" in status.stdout and "MANAGE_JOBS" in status.stdout,
                  "nova-status logs in with the stored pairing")
            check(re.search(r"^  \S+: (usable|unsupported|unavailable|not granted)", status.stdout, re.M) is not None,
                  "nova-status lists the capability manifest")
            check(secret not in status.stdout + status.stderr, "nova-status never prints the secret")

            closed = subprocess.run([args.cli, "nova-status", "--host", "127.0.0.1", "--nova-port", "1",
                                     "--nova-store", store], capture_output=True, text=True, timeout=20)
            check(closed.returncode == 1 and "TRANSPORT_ERROR" in closed.stderr,
                  "a closed port is a transport error, not a success")

            # One NOVA for every app (NOVA-HEN v0.1.0-dev.3 on): started again, and nobody reads its output any more.
            stop_bridge(bridge)
            bridge, lines, port = start_bridge(args.bridge, os.path.join(scratch, "bridge-data"), "--output-closed")
            second = os.path.join(scratch, "second-app.json")

            def app(command: str, kept: str) -> list[str]:
                return [args.cli, command, "--host", "127.0.0.1", "--nova-port", str(port), "--nova-store", kept]

            def logs_in(kept: str) -> bool:
                return subprocess.run(app("nova-status", kept), capture_output=True, text=True, timeout=20).returncode == 0

            check(logs_in(store), "after NOVA starts again the first app logs in with no new code")
            pair = subprocess.Popen(app("nova-pair", second), stdin=subprocess.PIPE,
                                    stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
            code = wait_for(lines, r"SIMULATED SCREEN: .*?(\d{6})").group(1)
            check(logs_in(store), "the first app is served while the second pairs")
            out, err = pair.communicate(code + "\n", timeout=20)
            check("on the console's screen" in out and code not in out + err,
                  "the second app says that the code is on the console's screen, and never the code")
            check(pair.returncode == 0 and "MANAGE_JOBS" in out and "ADMIN_OPERATIONS" not in out,
                  "the second app pairs by that code, with the usual grant")
            check(logs_in(second) and logs_in(store), "both apps log in to the same NOVA")
        finally:
            stop_bridge(bridge)

    print("NOVA Bridge integration: " + ("FAILED" if failures else "passed"), flush=True)
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
