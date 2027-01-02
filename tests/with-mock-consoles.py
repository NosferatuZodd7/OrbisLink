#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""Runs a command (the app's self-test) with two made-up consoles that answer.

    with-mock-consoles.py [--pane | --pages] <settings template> <host block 1-150> -- <command> ...

tools/mock-console/mock_console.py plays a PS4 (FTP and the installer, a few
packages, payloads and saves) at 127.100.<100 + block>.110 and a PS5 (FTP, the
installer and DPI v2, etaHEN's folder) at 127.100.<100 + block>.124, and
tools/mock-console/mock_store.py a Homebrew Store of made-up apps at
127.100.<100 + block>.102 (the built-in stores switched off: nothing leaves the
machine), on ports the system gives; addresses as long as they get, and each
test has its own block, so tests run side by side. The template (JSON) is the app's settings without the consoles; the consoles,
their ports and this PC's server (at .102) are added and the result
written to $XDG_CONFIG_HOME/orbislink/settings.json, afresh on every run.
The command's output and exit code are passed through.

--pane: for the surfaces of the transfers pane ("pane:..." in --selftest-layout):
the PS4 also has files with long names, an empty folder, one slow to list and
one it refuses to list, its transfers go slowly and the package "Pacote de Exemplo" fails to
install; packages to queue are on this PC, in $ORBISLINK_LAYOUT_FILES, and the
port of the installer in $ORBISLINK_LAYOUT_INSTALLER, that of the PS4's made-up
kernel log in $ORBISLINK_LAYOUT_KLOG. Two accounts are saved, and two made-up
Remote Play registrations: one on the PS4, one on a console not in the list.

--pages: for the games, captures, store, payloads, saves, trophies and
ShadowMountPlus pages (layout_pages_data.py): the PC's folders are made up
too ($HOME), and what the consoles have comes when the surface "full" asks.
A nexHEN package server with a full queue answers at 127.100.<100 + block>.125,
on the installer's port.
"""
import json
import os
import pathlib
import shutil
import socket
import subprocess
import sys
import tempfile

import layout_pages_data as pages_data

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


def package(path, title, number, padding=4096):
    subprocess.run([sys.executable, str(MOCK / "make_test_pkg.py"), str(path), "--title", title, "--content-id",
                    f"EP0000-CUSA0{number:04d}_00-JOGODEEXEMPLO{number:03d}", "--no-icon", "--padding", str(padding)],
                   check=True, stdout=subprocess.DEVNULL)


def pane_files(root4, pc):
    """What --pane adds to the PS4 and to this PC; the PS4's own options."""
    folder = root4 / "data/pkg"
    (folder / "Jogos de Exemplo da Sala").mkdir()
    (folder / "leia-me.txt").write_text("nome=Jogo de Exemplo\nregiao=EP\n" * 40)
    (folder / "Jogo-de-Exemplo-Parte-2.pkg").write_bytes(bytes(4 << 20))
    for n in range(1, 13):
        (folder / f"Jogo-de-Exemplo-com-um-nome-comprido-{n:02d}-v01.05.pkg").write_bytes(bytes(1 << 18))
    (root4 / "data/vazia").mkdir()
    (root4 / "data/lenta").mkdir()
    (root4 / "data/partida").mkdir()
    pc.mkdir()
    (pc / "leia-me.txt").write_text("nome=Jogo de Exemplo\n")
    package(pc / "Jogo-de-Exemplo.pkg", "Jogo de Exemplo", 1)
    package(pc / "feito.pkg", "Jogo de Exemplo", 1)
    package(pc / "falha.pkg", "Pacote de Exemplo", 2)
    package(pc / "a-instalar.pkg", "Aventura de Exemplo com um nome comprido", 3, 24 << 20)
    for n in range(1, 7):
        package(pc / f"a-seguir-{n}.pkg", f"Corrida de Exemplo {n}", 3 + n)
    return ["--slow", "3", "--fail", "Pacote de Exemplo", "--ftp-slow-download", "0.5", "--ftp-slow-folder", "lenta",
            "--ftp-broken-folder", "partida", "--klog-port", "0"]


def registrations(config):
    """Two accounts and two registrations, all zeros but for their names."""
    account = "AAAAAAAAAAA="
    (config / "registered-consoles.json").write_text(json.dumps(
        [{"nickname": name, "host_id": host, "account_id": account, "regist_key": "00000000", "rp_key": "00" * 16,
          "rp_key_type": 2, "target": 1000, "ps5": False}
         for name, host in (("Sala PS4", "000000000010"), ("Consola antiga da Sala", "000000000099"))]))
    return [{"label": "PlayerOne", "account_id": account}, {"label": "PlayerTwo", "account_id": "AQAAAAAAAAA="}]


def main():
    pane = sys.argv[1:2] == ["--pane"]
    pages = sys.argv[1:2] == ["--pages"]
    if pane or pages:
        del sys.argv[1]
    if len(sys.argv) < 5 or sys.argv[3] != "--":
        sys.exit(__doc__)
    template, block, command = sys.argv[1], int(sys.argv[2]), sys.argv[4:]
    pc, ps4, ps5, silent = (f"127.100.{100 + block}.{n}" for n in (102, 110, 124, 140))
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
        package(root4 / "data/pkg/Jogo-de-Exemplo.pkg", "Jogo de Exemplo", 0)
        subprocess.run([sys.executable, str(MOCK / "make_test_saves.py"), str(root4)], check=True,
                       stdout=subprocess.DEVNULL)
        options = pane_files(root4, work / "pc") if pane else []
        options5, environment = [], {}
        if pages:
            home, files, web, vault = (work / name for name in ("home", "pc", "web", "vault"))
            cache = home / ".cache/OrbisLink/OrbisLink"
            for folder in (files, web, vault):
                folder.mkdir()
            pages_data.on_this_pc(home, files)
            pages_data.consoles(root4, root5)
            subprocess.run([sys.executable, str(MOCK / "make_test_saves.py"), str(root5), "--ps5"], check=True,
                           stdout=subprocess.DEVNULL)
            answers = work / "shadowmount.json"
            answers.write_text(json.dumps(pages_data.shadowmount_answers()))
            hold = work / "hold"
            captures = root4 / "user/av_contents"
            options = ["--ftp-hold", str(hold), "--ftp-slow-folder", "lenta", "--ftp-broken-folder", "partida"]
            options5 = ["--ftp-hold", str(hold), "--shadowmount-port", "10101", "--shadowmount-answers", str(answers)]

            def job(**state):
                return lambda: answers.write_text(json.dumps(pages_data.shadowmount_answers(state)))
            # What the app under test asks for as it goes (kPaneSurfaces, layout_report.cpp).
            port = pages_data.serve(pc, web, {
                "/full": lambda: pages_data.full(root4, root5, vault, cache, files, web),
                "/gone": lambda: shutil.rmtree(files / "retirada", ignore_errors=True),
                "/back": lambda: (files / "retirada").mkdir(exist_ok=True),
                "/hold": hold.touch, "/release": lambda: hold.unlink(missing_ok=True),
                "/captures-refused": lambda: shutil.rmtree(captures, ignore_errors=True),
                "/captures-empty": lambda: captures.mkdir(parents=True, exist_ok=True),
                "/scan-refused": lambda: answers.write_text(json.dumps({"/api/v1/scan": {"status": 1}})),
                "/others": lambda: pages_data.others(root5), "/others-none": lambda: shutil.rmtree(root5 / "data/orbislink/activity"),
                "/job-none": job(), "/job-elsewhere": job(job_id=6), "/job-ours": job(job_id=7),
                "/job-failed": job(job_id=7, state="failed", active=False, result_error_reason="no_space")}, hold)
            environment = {
                "HOME": str(home), "XDG_CACHE_HOME": str(home / ".cache"), "ORBISLINK_LAYOUT_WEB": f"http://{pc}:{port}",
                "https_proxy": f"http://{pc}:{port}", "no_proxy": "", "ORBISLINK_NO_COVER_DOWNLOADS": "1",
                "ORBISLINK_CHEATS_URL": f"http://{pc}:{port}/cheats", "ORBISLINK_PATCHES_URL": f"http://{pc}:{port}/patch1.zip",
                "ORBISLINK_CLASSICS_ASSETS": str(files / "classics"),
                "ORBISLINK_CLASSICS_URL": f"http://{pc}:{port}/classics.tar.gz"}
        mocks = []
        try:
            process, ports4 = start(ps4, root4, "--ftp-port", "0", "--api-port", "0", *options)
            mocks.append(process)
            # One installer port in the settings for both consoles.
            process, ports5 = start(ps5, root5, "--ftp-port", "0", "--api-port", str(ports4["api_port"]), "--dpi-v2",
                                    *options5)
            mocks.append(process)
            if pages:
                pages_data.nexhen(f"127.100.{100 + block}.125", ports4["api_port"])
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
                             {"name": "Quarto PS5", "address": ps5, "type": "ps5",
                              "firmware": 0x1442},
                             # One that never answers.
                             *([{"name": "PS5 do escritório", "address": silent, "type": "ps5"}] if pages else [])],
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
            if pages:
                settings.update({"save_vault_folder": str(vault), "convert_output_folder": str(files / "pacotes")})
            if pane or pages:
                settings["accounts"] = registrations(config)
                settings["consoles"][0]["host_id"] = "000000000010"
            (config / "settings.json").write_text(json.dumps(settings))
            # No compiled QML kept from an earlier build: a file that uses a
            # changed one would run with the old one's property indexes.
            return subprocess.run(command, env={
                **os.environ, "QML_DISABLE_DISK_CACHE": "1", "ORBISLINK_LAYOUT_FILES": str(work / "pc"),
                "ORBISLINK_LAYOUT_INSTALLER": str(ports4["api_port"]),
                "ORBISLINK_LAYOUT_KLOG": str(ports4.get("klog_port", 0)), **environment}).returncode
        finally:
            for process in mocks:
                process.kill()
                process.wait()


if __name__ == "__main__":
    sys.exit(main())
