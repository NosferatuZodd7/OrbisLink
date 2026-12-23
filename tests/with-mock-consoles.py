#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""Runs a command (the app's self-test) with two made-up consoles that answer.

    with-mock-consoles.py <settings template> <host block 1-254> -- <command> ...

tools/mock-console/mock_console.py plays a PS4 (FTP and the installer, a few
packages, payloads and saves) at 127.0.<block>.10 and a PS5 (FTP, the
installer and DPI v2, etaHEN's folder) at 127.0.<block>.24, and
tools/mock-console/mock_store.py a Homebrew Store of made-up apps at
127.0.<block>.2 (the built-in stores switched off: nothing leaves the
machine), on ports the system gives; each test has its own block, so tests
run side by side. The template (JSON) is the app's settings without the consoles; the consoles,
their ports and this PC's server (127.0.<block>.2) are added and the result
written to $XDG_CONFIG_HOME/orbislink/settings.json, afresh on every run.
The command's output and exit code are passed through.
"""
import json
import os
import pathlib
import socket
import subprocess
import sys
import tempfile

HERE = pathlib.Path(__file__).resolve().parent
MOCK = HERE.parent / "tools" / "mock-console"


def start(host, root, *extra):
    process = subprocess.Popen([sys.executable, str(MOCK / "mock_console.py"), "--host", host, "--root", str(root),
                                "--print-ports", *extra], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True)
    line = process.stdout.readline()
    if not line:
        process.kill()
        sys.exit(f"the mock console on {host} did not start")
    return process, json.loads(line)


def free_port(host):
    with socket.socket() as probe:
        probe.bind((host, 0))
        return probe.getsockname()[1]


def main():
    if len(sys.argv) < 5 or sys.argv[3] != "--":
        sys.exit(__doc__)
    template, block, command = sys.argv[1], int(sys.argv[2]), sys.argv[4:]
    pc, ps4, ps5 = (f"127.0.{block}.{n}" for n in (2, 10, 24))
    with tempfile.TemporaryDirectory() as work:
        work = pathlib.Path(work)
        root4, root5 = work / "ps4", work / "ps5"
        for folder in ("data/pkg", "data/GoldHEN/payloads", "data/payloads"):
            (root4 / folder).mkdir(parents=True)
        for folder in ("data/etaHEN/payloads", "data/pkg"):
            (root5 / folder).mkdir(parents=True)
        # Stand-ins with example names; random bytes, never a real file. As many as
        # make the Payloads page longer than the tallest window: rows reach its foot.
        for name in ("data/payloads/exemplo.bin", "data/GoldHEN/payloads/exemplo-menu.bin",
                     *(f"data/payloads/exemplo-{n}.bin" for n in range(1, 17))):
            (root4 / name).write_bytes(os.urandom(2048))
        (root5 / "data/etaHEN/payloads/exemplo.elf").write_bytes(os.urandom(2048))
        subprocess.run([sys.executable, str(MOCK / "make_test_pkg.py"), str(root4 / "data/pkg/Jogo-de-Exemplo.pkg"),
                        "--title", "Jogo de Exemplo", "--content-id", "EP0000-CUSA00000_00-JOGODEEXEMPLO000",
                        "--no-icon", "--padding", "4096"], check=True, stdout=subprocess.DEVNULL)
        subprocess.run([sys.executable, str(MOCK / "make_test_saves.py"), str(root4)], check=True,
                       stdout=subprocess.DEVNULL)
        mocks = []
        try:
            process, ports4 = start(ps4, root4, "--ftp-port", "0", "--api-port", "0")
            mocks.append(process)
            # One installer port in the settings for both consoles.
            process, ports5 = start(ps5, root5, "--ftp-port", "0", "--api-port", str(ports4["api_port"]), "--dpi-v2")
            mocks.append(process)
            store = subprocess.Popen([sys.executable, str(MOCK / "mock_store.py"), "--host", pc, "--port", "0",
                                      "--print-port"], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True)
            mocks.append(store)
            store_port = json.loads(store.stdout.readline() or "{}").get("port")
            if not store_port:
                sys.exit(f"the mock store on {pc} did not start")
            settings = json.loads(pathlib.Path(template).read_text())
            settings.update({
                "console_address": ps4, "console_name": "Sala PS4",
                "consoles": [{"name": "Sala PS4", "address": ps4, "type": "ps4"},
                             {"name": "Quarto PS5", "address": ps5, "type": "ps5"}],
                "ftp_port": ports4["ftp_port"], "ftp_port_ps5": ports5["ftp_port"],
                "installer_port": ports4["api_port"],
                "http_bind_address": pc, "http_port": free_port(pc), "restrict_to_console_ip": False,
                "ftp_upload_directory": "/data/pkg/", "check_already_installed": False,
                "stores": [{"name": "Loja de Exemplo", "url": f"http://{pc}:{store_port}", "kind": "hb-store",
                            "enabled": True},
                           {"name": "prosperostore.net", "url": "https://prosperostore.net/api/v1/", "kind": "catalog",
                            "enabled": False},
                           {"name": "PKG-Zone", "url": "https://api.pkg-zone.com", "kind": "hb-store",
                            "enabled": False}],
            })
            config = pathlib.Path(os.environ["XDG_CONFIG_HOME"]) / "orbislink"
            config.mkdir(parents=True, exist_ok=True)
            (config / "settings.json").write_text(json.dumps(settings))
            return subprocess.run(command).returncode
        finally:
            for process in mocks:
                process.kill()
                process.wait()


if __name__ == "__main__":
    sys.exit(main())
