#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
# Bench only, never merged. Runs every measurement and prints the tables.
# usage: run.py <folder with the programs> <work folder> [windows|linux|wine] [parts]
# Needs the rights to add and remove an address (the client that vanishes);
# on Linux run it in a network namespace of its own (unshare -n).
import concurrent.futures
import json
import os
import statistics
import subprocess
import sys
import threading
import time

programs, work, system = os.path.abspath(sys.argv[1]), sys.argv[2], sys.argv[3]
parts = sys.argv[4].split(",") if len(sys.argv) > 4 else ["probe", "stop", "settle", "slow", "speed"]
assets = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", "src", "orbislink", "http", "web"))
ROUNDS = int(os.environ.get("BENCH_ROUNDS", "10"))
REPEATS = int(os.environ.get("BENCH_REPEATS", "2"))
SPEED_FILE = int(os.environ.get("BENCH_SPEED_MIB", "2048"))
MIB = 1024 * 1024
SERVER, CLIENT = "10.99.0.1", "10.99.0.2"
os.makedirs(work, exist_ok=True)
os.chdir(work)
rows = []


def quiet(*command):
    return subprocess.run(command, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL).returncode


def address(verb, value):
    if system == "windows":
        extra = ["255.255.255.255"] if verb == "add" else []
        # 1 is the loopback interface.
        return quiet("netsh", "interface", "ipv4", verb if verb == "add" else "delete", "address", "1", value, *extra)
    return quiet("ip", "addr", "add" if verb == "add" else "del", value + "/32", "dev", "lo")


def run(program, mode, **options):
    command = [os.path.join(programs, "bench_" + program + ("" if system == "linux" else ".exe")), mode]
    if system == "wine":
        command.insert(0, "wine")
    for name, value in options.items():
        command += ["--" + name.replace("_", "-"), str(value)]
    try:
        done = subprocess.run(command, stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=400)
        text = done.stdout.decode(errors="replace")
    except subprocess.TimeoutExpired:
        text = json.dumps({"error": "killed after 400 s"})
    found = [json.loads(line) for line in text.splitlines() if line.startswith("{")]
    for row in found or [{"error": "no output, exit " + str(done.returncode)}]:
        row.setdefault("test", mode)
        row.setdefault("program", program)
        row["options"] = {k: v for k, v in options.items() if k not in ("server_address", "client_address")}
        rows.append(row)
        print(json.dumps(row), flush=True)


def stop(program, label, **options):
    options["server_address"], options["client_address"] = SERVER, CLIENT
    vanish = options.get("client") == "vanish"
    for name in ("vanish.now", "vanish.done"):
        if os.path.exists(name):
            os.remove(name)
    address("add", CLIENT)
    if system == "windows":
        time.sleep(1)

    def remove():
        limit = time.time() + 60
        while time.time() < limit and not os.path.exists("vanish.now"):
            time.sleep(0.02)
        address("del", CLIENT)
        open("vanish.done", "w").close()

    helper = threading.Thread(target=remove)
    if vanish:
        helper.start()
    run(program, "stop", **options)
    rows[-1]["case"] = label
    if vanish:
        helper.join()


def make(name, size):
    if not os.path.exists(name) or os.path.getsize(name) != size:
        program = os.path.join(programs, "bench_base" + ("" if system == "linux" else ".exe"))
        subprocess.run((["wine"] if system == "wine" else []) + [program, "file", "--file", name, "--size", str(size)], check=True)


if system != "windows":
    quiet("ip", "link", "set", "lo", "up")
    quiet("ip", "route", "add", "default", "dev", "lo")
address("add", SERVER)
make("big.bin", SPEED_FILE * MIB)

if "probe" in parts:
    for wake in ("shutdown", "cancel", "close"):
        run("base", "probe", wake=wake)

if "stop" in parts:
    for _ in range(REPEATS):
        for program in ("base", "new"):
            common = dict(server="install", file="big.bin")
            stop(program, "1 client reads nothing more", clients=1, **common)
            stop(program, "4 clients read nothing more", clients=4, **common)
            stop(program, "1 client, from the destructor", clients=1, how="destructor", **common)
            stop(program, "1 client vanished", clients=1, client="vanish", **common)

if "settle" in parts:
    for _ in range(REPEATS):
        for wait in (0, 1, 10, 100, 300, 1500):
            stop("new", f"stopped {wait} ms after the first bytes", server="install", file="big.bin", read_first=64, settle_ms=wait)
        for program in ("base", "new"):
            for clients in (1, 4):
                stop(program, f"{clients} still reading at about 1 MB/s", server="install", file="big.bin", client="reading",
                     clients=clients, settle_ms=3000)

if "slow" in parts:
    make("pause.bin", 512 * MIB)
    make("rate.bin", 64 * MIB)
    with concurrent.futures.ThreadPoolExecutor(5) as pool:
        for program in ("base", "new"):
            pool.submit(run, program, "slow", server="install", pause_file="pause.bin", rate_file="rate.bin")
    os.remove("pause.bin")
    os.remove("rate.bin")

if "speed" in parts:
    variants = ["base", "new"]
    combinations = [(1, 0), (4, 0), (1, 16 * MIB), (4, 16 * MIB)]
    run("base", "speed", file="big.bin", clients=1, part=0)  # the file into memory
    rows.pop()
    for turn in range(ROUNDS):
        order = variants[turn % 2:] + variants[:turn % 2]
        for clients, part in combinations:
            for program in order:
                run(program, "speed", file="big.bin", clients=clients, part=part)

address("del", SERVER)
address("del", CLIENT)
os.remove("big.bin")

out = []
failed = [r for r in rows if "error" in r and r["test"] != "probe"]
probes = [r for r in rows if r["test"] == "probe"]
if probes:
    out += ["### Plain sockets: what wakes a waiting send", "", "| done | bytes taken first | woke | s | send | error |",
            "|---|---|---|---|---|---|"]
    out += [f"| {r['wake']} | {r['taken']} | {r['woke']} | {r['seconds']} | {r['send']} | {r['error']} |" for r in probes]
stops = [r for r in rows if r["test"] == "stop" and "error" not in r]
if stops:
    out += ["", "### Time stop() takes (s)", "",
            "| server | code | case | each run | full: sent / at client / still | answers | delivered | client closed after a hang |",
            "|---|---|---|---|---|---|---|---|"]
    keys = []
    for r in stops:
        if (r["server"], r["variant"], r["case"]) not in keys:
            keys.append((r["server"], r["variant"], r["case"]))
    for key in keys:
        same = [r for r in stops if (r["server"], r["variant"], r["case"]) == key]
        times = ", ".join("HANG >30" if r["hang"] else f"{r['seconds']:.3f}" for r in same)
        one = same[-1]
        closed = ", ".join(f"{r['freed_after_close']:.3f}" if r["freed_after_close"] >= 0 else "still held" for r in same if r["hang"])
        out.append(f"| {key[0]} | {key[1]} | {key[2]} | {times} | {one['counter']} / {one['at_client']} / {one['still_seconds']} s"
                   f" | {one['answer_bytes']} | {one['delivered']} | {closed} |")
slow = [r for r in rows if r["test"] == "slow" and "error" not in r]
if slow:
    out += ["", "### Slow but honest readers", "", "| server | code | client | bytes | s | whole (SHA-256) | CPU s |", "|---|---|---|---|---|---|---|"]
    out += [f"| {r['server']} | {r['variant']} | {r['client']} | {r['bytes']} | {r['seconds']} | {r['whole']} | {r['process_cpu']} |" for r in slow]
speed = [r for r in rows if r["test"] == "speed" and "error" not in r]
if speed:
    out += ["", "### Install server's speed (MB/s)", "",
            "| connections | asked | code | each run | median | min - max | server CPU s, median (min - max) | all whole |",
            "|---|---|---|---|---|---|---|---|"]
    for clients, part in combinations:
        for variant in ("old", "new"):
            same = [r for r in speed if (r["clients"], r["part"], r["variant"]) == (clients, part, variant)]
            if not same:
                continue
            rates, cpu = [r["mb_per_s"] for r in same], [r["server_cpu"] for r in same]
            out.append(f"| {clients} | {'16 MiB parts' if part else 'whole file'} | {variant} | {', '.join(map(str, rates))}"
                       f" | {statistics.median(rates):.0f} | {min(rates)} - {max(rates)}"
                       f" | {statistics.median(cpu):.2f} ({min(cpu):.2f} - {max(cpu):.2f}) | {all(r['whole'] for r in same)} |")
if failed:
    out += ["", "### Runs without a result", ""] + ["- " + json.dumps(r) for r in failed]
text = "\n".join(out) + "\n"
print(text)
with open("results.md", "w") as file:
    file.write(text)
with open("results.jsonl", "w") as file:
    file.writelines(json.dumps(r) + "\n" for r in rows)
