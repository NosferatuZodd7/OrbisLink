#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""A console whose FTP server sends programs decrypted, as ftpsrv does: what the app copies out of a PS5, to this PC or to
another drive, is what the PS5 has. A console that is not known to be a PS5 is never told SELF."""

import argparse
import glob
import hashlib
import json
import os
import subprocess
import sys
import tempfile
import time

from run_consoles import App
from run_integration import child_env, free_port

PROGRAM = b"\x54\x14\xf5\xee" + bytes(range(256)) * 300
DECRYPTED = b"\x7fELF" + PROGRAM[8:]  # as the fake console sends it


def read(path: str) -> bytes:
    if not os.path.exists(path):
        return b""
    with open(path, "rb") as file:
        return file.read()


def files_page(app: App, home: str, game: str) -> None:
    """What a person has on the PC stays, and what is there already is not brought again."""
    listed, folder = len(PROGRAM) - 4, os.path.join(home, "files")
    os.makedirs(folder)
    mine = os.path.join(folder, "eboot.bin")

    def download(ended: int) -> None:
        app.ask(f"download {listed} {folder} /data/game/eboot.bin")
        app.wait("downloaded", lambda seen: seen["copies"].count("done") == ended)

    # Of the version before, stopped half way: that half is of it decrypted.
    with open(mine + ".part", "wb") as out:
        out.write(DECRYPTED[:5000])
    for ended in (2, 3):
        download(ended)
        assert os.listdir(folder) == ["eboot.bin"] and read(mine) == PROGRAM, f"{ended}: {os.listdir(folder)}"
    with open(mine, "wb") as out:  # another program brought it decrypted: of the size that the page lists
        out.write(DECRYPTED)
    download(4)
    assert read(mine) == DECRYPTED, "the file that was on the PC is another now"
    assert read(os.path.join(folder, "eboot (2).bin")) == PROGRAM, os.listdir(folder)

    # Ready to drag: kept, unless the version before kept it, decrypted.
    payload = b"\x7fELF" + bytes(3000)
    with open(os.path.join(game, "payload.elf"), "wb") as out:
        out.write(payload)
    cache = os.path.join(home, "config", "orbislink", "cache", "ftp")
    before = os.path.join(cache, hashlib.sha1(b"/data/game").hexdigest()[:10])
    os.makedirs(before)
    with open(os.path.join(before, "eboot.bin"), "wb") as out:
        out.write(DECRYPTED)

    def kept(name: str, wanted: bytes) -> str:
        return next((path for path in glob.glob(os.path.join(cache, "*", name)) if read(path) == wanted), "")

    for name, size, wanted in (("eboot.bin", listed, PROGRAM), ("payload.elf", len(payload), payload)):
        app.ask(f"drag {size} /data/game/{name}")
        app.wait(f"{name} is here", lambda seen: seen["status"] == f"{name} is ready to drag.")
        with open(kept(name, wanted), "r+b") as out:  # marked, to tell it from the same brought again
            out.seek(len(wanted) - 4)
            out.write(b"kept")
        app.ask(f"drag {size} /data/game/{name}")
        time.sleep(1.5)
        assert kept(name, wanted[:-4] + b"kept"), f"{name} was brought again"
        os.remove(kept(name, wanted[:-4] + b"kept"))


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--gui", required=True)
    parser.add_argument("--mock", required=True)
    arguments = parser.parse_args()
    for kind in ("ps5", ""):
        with tempfile.TemporaryDirectory() as home:
            root, config, here = (os.path.join(home, *names) for names in (("console",), ("config", "orbislink"), ("here",)))
            game, moved = os.path.join(root, "data", "game"), os.path.join(root, "mnt", "usb0", "game")
            for folder in (game, config, here):
                os.makedirs(folder)
            with open(os.path.join(game, "eboot.bin"), "wb") as out:
                out.write(PROGRAM)
            heard_in = os.path.join(home, "console.out")
            with open(heard_in, "w", encoding="utf-8") as out:
                mock = subprocess.Popen([sys.executable, arguments.mock, "--ftp-port", str(free_port()), "--api-port", str(free_port()),
                                         "--root", root, "--print-ports", "--ftp-decrypts", "--ftp-greeting", "220 ready"],
                                        stdout=out, text=True, encoding="utf-8",
                                        env=child_env())
            app = None
            try:
                end = time.monotonic() + 20
                while b"\n" not in read(heard_in) and time.monotonic() < end:
                    time.sleep(0.05)
                ports = json.loads(read(heard_in).splitlines()[0])
                with open(os.path.join(config, "settings.json"), "w", encoding="utf-8") as out:
                    json.dump({"check_for_updates": False, "first_run_done": True, "stable_channel_defaulted": True,
                               "console_name": "C", "console_address": "127.0.0.1", "http_port": free_port(),
                               "http_bind_address": "127.0.0.1",
                               "consoles": [{"name": "C", "address": "127.0.0.1", "type": kind, "ftp_port": ports["ftp_port"],
                                             "installer_port": ports["api_port"]}]}, out)
                app = App(arguments.gui, home)
                app.wait("it answers", lambda seen: seen["ftp"])
                if kind:  # listed decrypted, 4 bytes smaller
                    app.ask(f"copy 127.0.0.1 {len(PROGRAM) - 4} /data/game/eboot.bin {here}")
                    app.wait("copied to this PC", lambda seen: os.path.exists(os.path.join(here, "eboot.bin")))
                    assert read(os.path.join(here, "eboot.bin")) == PROGRAM, "the copy on this PC is another file"
                    files_page(app, home, game)
                end = time.monotonic() + 40
                while os.path.exists(game) and time.monotonic() < end:  # not taken while a folder is being listed
                    app.ask("carry /mnt/usb0 /data/game")
                    time.sleep(1)
                assert not os.path.exists(game), f"not moved: {read(os.path.join(home, 'app.log'))[-2000:]!r}"
                same = read(os.path.join(moved, "eboot.bin")) == PROGRAM
                said = b"FTP: SELF" in read(heard_in)
                assert same == said == bool(kind), f"{kind}: the same {same}, told {said}"
                app.quit()
                app = None
            finally:
                if app:
                    app.kill()
                mock.terminate()
                mock.wait(timeout=10)
            print(f"[ok]   {kind or 'a console of a kind not known: as before'}", flush=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
