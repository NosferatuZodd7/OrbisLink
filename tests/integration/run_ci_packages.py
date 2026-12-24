#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""scripts/ci-packages.sh with the real apt and dpkg, in a folder of its own.

Two mirrors on this machine offer made-up, empty packages with the names and
versions the script asks for, and a newer version of each. The first mirror
can trickle: always sending, never done, which no apt timeout notices.
"""

from __future__ import annotations

import hashlib
import http.server
import os
import re
import shutil
import subprocess
import sys
import tempfile
import threading
import time
import urllib.parse

SCRIPT = os.path.abspath(sys.argv[1])
LIMIT = 3  # seconds for each command of the script
WORK = tempfile.mkdtemp(prefix="ci-packages-")
REPO, CACHE, ROOT = (os.path.join(WORK, name) for name in ("repo", "cache", "root"))
MIRRORS = os.path.join(WORK, "mirrors")


class Mirror(http.server.ThreadingHTTPServer):
    daemon_threads = True

    def __init__(self):
        super().__init__(("127.0.0.1", 0), Handler)
        self.trickles = ()  # ends of the names it never finishes
        self.asked, self.resumed, self.longest_silence = [], 0, 0.0
        threading.Thread(target=self.serve_forever, daemon=True).start()

    def handle_error(self, request, client_address):
        pass  # a client that was stopped at its limit


class Handler(http.server.BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def do_GET(self):
        mirror, name = self.server, os.path.basename(urllib.parse.unquote(self.path))
        mirror.asked.append(name)
        try:
            with open(os.path.join(REPO, name), "rb") as file:
                body = file.read()
        except OSError:
            self.send_error(404)
            return
        start = int((re.match(r"bytes=(\d+)-", self.headers.get("Range", "")) or [0, 0])[1])
        mirror.resumed += start > 0
        self.send_response(206 if start else 200)
        if start:
            self.send_header("Content-Range", f"bytes {start}-{len(body) - 1}/{len(body)}")
        self.send_header("Content-Length", str(len(body) - start))
        self.end_headers()
        if not name.endswith(mirror.trickles or ("\0",)):
            self.wfile.write(body[start:])
            return
        last = time.monotonic()
        for at in range(start, len(body)):
            self.wfile.write(body[at:at + 1])
            time.sleep(0.02)
            mirror.longest_silence = max(mirror.longest_silence, time.monotonic() - last)
            last = time.monotonic()


def make_repo() -> dict[str, str]:
    """The packages of the script's list, and their versions."""
    names = subprocess.run(
        ["bash", "-c", f'eval "$(sed -n "/^case/,/^esac/p" "{SCRIPT}")"; printf "%s\\n" "${{packages[@]}}"', "x", "mingw"],
        capture_output=True, text=True, check=True).stdout.split()
    wanted = dict(name.split("=") for name in names)
    index = ""
    os.mkdir(REPO)
    for name, version in wanted.items():
        for offered in (version, version + ".1"):
            tree = os.path.join(WORK, "tree")
            os.makedirs(tree + "/DEBIAN", mode=0o755)
            control = (f"Package: {name}\nVersion: {offered}\nArchitecture: all\n"
                       "Maintainer: Nobody <nobody@example.com>\nDescription: made up\n")
            with open(tree + "/DEBIAN/control", "w") as file:
                file.write(control)
            path = f"{REPO}/{name}_{offered}_all.deb"
            subprocess.run(["dpkg-deb", "-Znone", "--root-owner-group", "-b", tree, path],
                           check=True, stdout=subprocess.DEVNULL)
            shutil.rmtree(tree)
            data = open(path, "rb").read()
            index += (f"{control}Filename: ./{os.path.basename(path)}\nSize: {len(data)}\n"
                      f"SHA256: {hashlib.sha256(data).hexdigest()}\n\n")
    with open(REPO + "/Packages", "w") as file:
        file.write(index)
    return wanted


def machine(*mirrors: Mirror) -> dict[str, str]:
    """A machine with nothing installed. Its environment."""
    shutil.rmtree(ROOT, ignore_errors=True)
    for folder in ("var/lib/dpkg/info", "var/lib/dpkg/updates", "etc/apt/none", "lists", "bin"):
        os.makedirs(f"{ROOT}/{folder}")
    open(ROOT + "/var/lib/dpkg/status", "w").close()
    with open(MIRRORS, "w") as file:
        for priority, mirror in enumerate(mirrors, 1):
            file.write(f"http://127.0.0.1:{mirror.server_port}/\tpriority:{priority}\n")
            mirror.trickles, mirror.asked, mirror.resumed, mirror.longest_silence = (), [], 0, 0.0
    with open(ROOT + "/etc/apt/sources.list", "w") as file:
        file.write(f"deb [trusted=yes] mirror+file:{MIRRORS} ./\n")
    with open(ROOT + "/apt.conf", "w") as file:
        file.write(f'''Dir::Etc "{ROOT}/etc/apt"; Dir::Etc::parts "none"; Dir::Etc::sourceparts "none";
Dir::Etc::preferencesparts "none"; Dir::Etc::trustedparts "none"; Dir::Etc::main "none/main";
Dir::State "{ROOT}"; Dir::State::lists "{ROOT}/lists"; Dir::State::status "{ROOT}/var/lib/dpkg/status";
Dir::Cache "{ROOT}"; Dir::Log "{ROOT}"; Acquire::Languages "none"; APT::Architecture "amd64";
APT::Update::Post-Invoke ""; DPkg::Options {{ "--root={ROOT}"; "--force-not-root"; "--force-bad-path"; "--log=/dev/null"; }};
''')
    with open(ROOT + "/bin/sudo", "w") as file:
        file.write('#!/bin/sh\nexec "$@"\n')
    os.chmod(ROOT + "/bin/sudo", 0o755)
    return {"PATH": f"{ROOT}/bin:/usr/sbin:/usr/bin:/sbin:/bin", "HOME": WORK, "LC_ALL": "C.UTF-8",
            "APT_CONFIG": ROOT + "/apt.conf", "ORBISLINK_APT_LIMIT": str(LIMIT), "ORBISLINK_APT_MIRRORS": MIRRORS}


def forget() -> None:
    """The same machine and its lists, with nothing installed again."""
    shutil.rmtree(ROOT + "/var/lib/dpkg/info")
    os.mkdir(ROOT + "/var/lib/dpkg/info")
    open(ROOT + "/var/lib/dpkg/status", "w").close()


output = ""


def run(environment: dict[str, str]) -> tuple[int, float]:
    global output
    start = time.monotonic()
    done = subprocess.run([SCRIPT, "mingw", CACHE], env=environment, stdin=subprocess.DEVNULL,
                          stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, timeout=60)
    output = done.stdout
    return done.returncode, time.monotonic() - start


def installed() -> dict[str, str]:
    with open(ROOT + "/var/lib/dpkg/status") as file:
        text = file.read()
    return dict(re.findall(r"Package: (\S+)\nStatus: install ok installed\n(?:.+\n)*?Version: (\S+)\n", text))


def check(what: str, ok: bool) -> None:
    print(f"[{'ok' if ok else 'FAILED'}]  {what}", flush=True)
    if not ok:
        print(output)
        sys.exit(1)


def debs(mirror: Mirror) -> int:
    return sum(name.endswith(".deb") for name in mirror.asked)


def main() -> None:
    wanted = make_repo()
    first, second, third, down = Mirror(), Mirror(), Mirror(), Mirror()
    down.shutdown()
    down.server_close()

    environment = machine(first, second)
    code, _ = run(environment)
    check("without a cache, everything is downloaded", code == 0 and debs(first) == len(wanted))
    check("the versions are the script's, with newer ones on offer", installed() == wanted)
    check("the cache has every package and nothing of apt's own",
          sorted(os.listdir(CACHE)) == sorted(f"{name}_{version}_all.deb" for name, version in wanted.items()))

    forget()
    first.asked.clear()
    second.asked.clear()
    code, _ = run(environment)
    check("with the cache, no mirror is asked", code == 0 and installed() == wanted and not first.asked + second.asked)

    # The same name and size, other content; the lists already know the real one.
    altered = os.path.join(CACHE, sorted(os.listdir(CACHE))[0])
    genuine = open(altered, "rb").read()
    with open(altered, "wb") as file:
        file.write(genuine.replace(b"made up", b"altered"))
    forget()
    code, _ = run(environment)
    check("an altered package in the cache is never installed",
          code == 0 and installed() == wanted and open(altered, "rb").read() == genuine)

    environment = machine(first, second)
    code, _ = run(environment)
    check("on a new machine, only the lists are asked for", code == 0 and installed() == wanted and debs(first) == 0)

    # The same again on a new machine, with another cut short and one missing.
    cut, missing = (os.path.join(CACHE, name) for name in sorted(os.listdir(CACHE))[1:3])
    with open(altered, "wb") as file:
        file.write(genuine.replace(b"made up", b"altered"))
    os.truncate(cut, 100)
    os.remove(missing)
    environment = machine(first, second)
    code, _ = run(environment)
    check("an altered, a cut and a missing package are downloaded again, and only they",
          code == 0 and installed() == wanted and debs(first) == 3 and open(altered, "rb").read() == genuine)

    for name in os.listdir(CACHE):
        size = os.path.getsize(os.path.join(CACHE, name))
        with open(os.path.join(CACHE, name), "wb") as file:
            file.write(b"\0" * size)
    environment = machine(first, second)
    code, _ = run(environment)
    check("a cache of only rubbish is downloaded whole", code == 0 and installed() == wanted and debs(first) == len(wanted))

    for part, name in ((".deb", "a package"), ("Packages", "the lists")):
        shutil.rmtree(CACHE)
        environment = machine(first, second)
        first.trickles = (part,)
        code, took = run(environment)
        check(f"a mirror that never ends {name} is stopped after {LIMIT} s and the next one is asked ({took:.1f} s)",
              code == 0 and installed() == wanted and LIMIT <= took < 4 * LIMIT and debs(second) > 0)
        check(f"it was never silent for more than half a second ({first.longest_silence:.2f} s)",
              0 < first.longest_silence < 0.5)
        if part == ".deb":
            check("the next mirror goes on where the slow one stopped", second.resumed > 0)

    shutil.rmtree(CACHE)
    environment = machine(first, second, third)
    first.trickles = second.trickles = (".deb",)
    code, took = run(environment)
    check(f"two slow mirrors: the third is asked ({took:.1f} s)", code == 0 and installed() == wanted and debs(third) > 0)

    shutil.rmtree(CACHE)
    environment = machine(first)
    first.trickles = (".deb",)
    code, took = run(environment)
    check(f"with only a slow mirror the step fails, after three tries ({took:.1f} s)",
          code != 0 and not installed() and 3 * LIMIT <= took < 6 * LIMIT)

    # Ubuntu took one of the versions away and has a newer one.
    name, version = sorted(wanted.items())[-1]
    with open(REPO + "/Packages") as file:
        entries = file.read().split("\n\n")
    with open(REPO + "/Packages", "w") as file:
        file.write("\n\n".join(entry for entry in entries if f"/{name}_{version}_all.deb" not in entry))
    environment = machine(first, second)
    code, took = run(environment)
    says_gone = f"update scripts/ci-packages.sh: {name}={version} (now: {version}.1)"
    check(f"a version that no longer exists is said so at once, with the one there is ({took:.1f} s)",
          code != 0 and not installed() and says_gone in output and "asking the next one" not in output
          and debs(first) + debs(second) == 0)

    # The same words are never used while a list is missing, even where apt says that all went well.
    environment = machine(first)
    with open(ROOT + "/etc/apt/sources.list", "a") as file:
        file.write(f"deb [trusted=yes] http://127.0.0.2:{down.server_port}/ ./\n")
    with open(ROOT + "/apt.conf", "a") as file:
        file.write('Acquire::Retries "0";\n')  # they would take longer than LIMIT
    code, _ = run(environment)
    check("a list that did not arrive is not taken for a version that no longer exists",
          code != 0 and "no longer has" not in output and "mirrors failed" in output
          and output.count("asking the next one") == 2)

    # Whatever the script starts has this folder in its environment.
    left = subprocess.run(f"grep -ls '{ROOT}' /proc/[0-9]*/environ", shell=True, capture_output=True, text=True).stdout
    check("no apt is left behind", not left)


try:
    main()
finally:
    shutil.rmtree(WORK, ignore_errors=True)
