# SPDX-License-Identifier: AGPL-3.0-or-later
"""What the pages of the layout check show (with-mock-consoles.py --pages):
made-up games, captures, trophies, payloads, saves and discs, on two mock
consoles and on this PC. Example names only, random bytes, never a real file.

The consoles start with little ("bare": the pages' empty and error states);
a GET of /full on the server started here puts the rest in place. The same
server is the https proxy of the app under test: it refuses everything after
a pause, so a list being read, and one that could not be, are always seen.
"""
import http.server
import json
import os
import pathlib
import sqlite3
import struct
import subprocess
import sys
import threading
import time
import zipfile
import zlib

HERE = pathlib.Path(__file__).resolve().parent
MOCK = HERE.parent / "tools" / "mock-console"
sys.path.insert(0, str(MOCK))
from make_test_pkg import build_sfo  # noqa: E402

LONG = "Aventura de Exemplo com um nome mesmo muito comprido: Edição Completa"
GAMES = [("CUSA00001", LONG), ("CUSA00002", "Aventura de Exemplo"), ("CUSA00003", "Corrida de Exemplo"),
         ("CUSA00004", "Plataformas de Exemplo"), ("CUSA00005", "RPG de Exemplo"), ("CUSA00006", "Puzzle de Exemplo"),
         ("CUSA00007", "Futebol de Exemplo"), ("CUSA00008", "Xadrez de Exemplo")]
PLAYERS = [("1a2b3c4d", "PlayerOne"), ("2b3c4d5e", "PlayerTwo")]


def png(path, shade, size=(320, 180)):
    """A plain picture of one colour."""
    width, height = size
    row = b"\0" + bytes([shade % 200 + 30, shade * 3 % 200 + 30, 160]) * width

    def chunk(kind, body):
        return struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body))
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0))
                     + chunk(b"IDAT", zlib.compress(row * height)) + chunk(b"IEND", b""))


def pkg(path, title, title_id, category="gd", version="01.00", *more):
    path.parent.mkdir(parents=True, exist_ok=True)
    subprocess.run([sys.executable, str(MOCK / "make_test_pkg.py"), str(path), "--title", title, "--content-id",
                    f"EP0000-{title_id}_00-JOGODEEXEMPLO000", "--category", category, "--app-version", version,
                    "--no-icon", "--padding", "4096", *more], check=True, stdout=subprocess.DEVNULL)


def app_folder(folder, title_id, name, version):
    """A PS5 app folder."""
    (folder / "sce_sys").mkdir(parents=True, exist_ok=True)
    (folder / "eboot.bin").write_bytes(os.urandom(4096))
    (folder / "sce_sys/param.json").write_text(json.dumps(
        {"titleId": title_id, "contentVersion": version,
         "localizedParameters": {"defaultLanguage": "en-US", "en-US": {"titleName": name}}}))


def trophies(root, user, name, done):
    folder = root / "user/home" / user / "trophy/db"
    folder.mkdir(parents=True)
    (root / "user/home" / user / "username.dat").write_bytes(name.encode().ljust(32, b"\0"))
    db = sqlite3.connect(folder / "trophy_local.db")
    grades = ("platinum", "gold", "silver", "bronze")
    db.execute("CREATE TABLE tbl_trophy_title (id INTEGER, trophy_title_id TEXT, title TEXT, description TEXT, "
               "status INTEGER, trophy_num INTEGER, unlocked_trophy_num INTEGER, progress INTEGER, "
               + ", ".join(f"{g}_num INTEGER, unlocked_{g}_num INTEGER" for g in grades) + ")")
    db.execute("CREATE TABLE tbl_trophy_flag (title_id INTEGER, trophyid INTEGER, groupid INTEGER, title TEXT, "
               "description TEXT, grade INTEGER, unlocked INTEGER, visible INTEGER, time_unlocked TEXT, rarity REAL)")
    for number, (_, title) in enumerate(GAMES, 1):
        total, got = 24, max(0, done - number)
        counts = [0] * 5
        won = [0] * 5
        for n in range(total):
            grade = 1 if n == 0 else 2 if n < 4 else 3 if n < 10 else 4
            counts[grade] += 1
            won[grade] += n < got
            text = ("Terminar todos os capítulos da história sem perder uma única vez, na dificuldade mais alta, "
                    "e apanhar cada peça escondida pelo caminho" if n % 5 == 0 else "Chegar ao fim do nível")
            words = "O troféu com o nome mais comprido de todo o jogo de exemplo" if n % 7 == 0 else f"Troféu {n + 1}"
            db.execute("INSERT INTO tbl_trophy_flag VALUES (?,?,?,?,?,?,?,?,?,?)",
                       (number, n, 0, words, text, grade, n < got, n % 6 != 5,
                        f"2026-11-{n % 28 + 1:02d}T21:30:00.000Z" if n < got else None, 1.5 + n * 3))
        db.execute("INSERT INTO tbl_trophy_title VALUES (?,?,?,?,0,?,?,?," + ",".join("?" * 8) + ")",
                   (number, f"NPWR0000{number}_00", title, "", total, got, got * 100 // total,
                    *(value for g in range(1, 5) for value in (counts[g], won[g]))))
    db.commit()
    db.close()


PICTURED = {"exemplo-ftp.elf": "a1" * 32, "exemplo-menu-com-um-nome-mesmo-muito-comprido-para-a-linha.elf": "b2" * 32,
            "shadowmountplus.elf": "c3" * 32}  # payload → its picture's key


def catalog():
    def item(name, version, category, text):
        return {"name": name, "filename": name, "url": "https://example.com/payloads/" + name,
                "source": "https://example.com/" + name.split(".")[0], "description": text,
                "last_update": "2026-11-14", "version": version, "category": category,
                "icon_key": PICTURED.get(name, ""), "checksum": "0" * 64}
    return json.dumps({"payloads": [
        item("exemplo-ftp.elf", "v1.2", "Tools", "An FTP server on the console"),
        item("exemplo-menu-com-um-nome-mesmo-muito-comprido-para-a-linha.elf", "v1.1", "Menus",
             "A menu of shortcuts on the home screen, with a description that goes on for as long as the longest ones "
             "of the list do, and then a little more"),
        item("exemplo-cheats.elf", "v2.4", "Games", "Cheat menu for games"),
        *(item(f"exemplo-{n}.elf", "v1.0", "Tools", "A tool of the console") for n in range(1, 9)),
        item("shadowmountplus.elf", "v1.0", "Tools", "Mounts game images, and puts homebrew app folders on the home "
                                                     "screen")]})


def cheat_files(web):
    """The lists, and a cheat file for the first game; the patches' archive."""
    for kind in ("json", "shn", "mc4"):
        (web / "cheats").mkdir(parents=True, exist_ok=True)
        lines = [f"{tid}_01.0{v}.{kind}={title}" for tid, title in GAMES for v in range(4)] if kind == "json" else []
        (web / "cheats" / f"{kind}.txt").write_text("\n".join(lines) + "\n")
    for v in range(4):
        mods = [{"name": name, "type": "checkbox", "memory": [{"offset": "1000", "on": "90", "off": "75"}]}
                for name in ("Vidas infinitas", "Tempo parado no cronómetro de cada corrida, também nas de noite",
                             "Dinheiro no máximo", "Um só golpe")]
        for tid, title in GAMES:
            (web / "cheats/json").mkdir(parents=True, exist_ok=True)
            (web / f"cheats/json/{tid}_01.0{v}.json").write_text(json.dumps(
                {"name": title, "id": tid, "version": f"01.0{v}", "process": "eboot.bin", "credits": ["PlayerOne"],
                 "mods": mods}))
    patches = "".join(
        f'<Metadata Title="{title}" Name="{name}" Note="{note}" Author="PlayerTwo" PatchVer="1.0" '
        f'AppVer="all" AppElf="eboot.bin"><PatchList><Line Type="bytes" Address="0x00400000" Value="9090"/>'
        "</PatchList></Metadata>"
        for title in ("Aventura de Exemplo",)
        for name, note in (("60 FPS", ""), ("Sem o vídeo de abertura e sem os avisos do arranque do jogo",
                                          "Só para a versão 01.00: noutra versão o jogo não abre")))
    with zipfile.ZipFile(web / "patch1.zip", "w") as archive:
        for tid, _ in GAMES:
            archive.writestr(f"patches/xml/{tid}.xml", '<?xml version="1.0" encoding="utf-8"?><Patch><TitleID>'
                             f"<ID>{tid}</ID></TitleID>" + patches + "</Patch>")


def on_this_pc(home, files):
    """Downloads (packages, an app folder, a disc, archives), an empty Desktop, a folder of discs."""
    for name in ("Desktop", "Documents", "Downloads"):
        (home / name).mkdir(parents=True)
    down = home / "Downloads"
    pkg(down / "Jogo-de-Exemplo.pkg", LONG, "CUSA00001", "gd", "01.00", "--firmware", "11.00", "--official")
    pkg(down / "atualizacao.pkg", LONG, "CUSA00001", "gp", "01.05")
    pkg(down / "expansao.pkg", LONG, "CUSA00001", "ac")
    pkg(down / "copia de atualizacao.pkg", LONG, "CUSA00001", "gp", "01.05")
    for tid, title in GAMES[2:]:
        pkg(down / f"{title}.pkg", title, tid)
    (down / "estragado.pkg").write_bytes(b"\x7fCNT" + bytes(100))
    (down / "exemplo-menu.elf").write_bytes(b"\x7fELF" + os.urandom(2048))
    app_folder(down / "PPSA00003", "PPSA00003", "Jogo de Exemplo PS5 com um nome comprido", "1.1.1")
    (down / "Jogos de Exemplo da Sala").mkdir()
    pkg(down / "Jogos de Exemplo da Sala/jogo.pkg", "Jogo de Exemplo", "CUSA00010")
    for tid, name, version in (("PPSA00001", "Aplicação de Exemplo com um nome mesmo muito comprido para a linha", "1.2.0"),
                               ("PPSA00007", "Leitor de Exemplo", "0.3")):
        with zipfile.ZipFile(down / f"{tid}-{version}-exemplo-com-um-nome-comprido.zip", "w") as archive:
            archive.writestr(f"{tid}/eboot.bin", os.urandom(4096))
            archive.writestr(f"{tid}/sce_sys/param.json", json.dumps(
                {"titleId": tid, "contentVersion": version,
                 "localizedParameters": {"defaultLanguage": "en-US", "en-US": {"titleName": name}}}))
    with zipfile.ZipFile(down / "fotografias.zip", "w") as archive:
        archive.writestr("leia-me.txt", "exemplo")
    disc = [sys.executable, str(MOCK / "make_test_disc.py")]
    for folder, name, kind, serial in (
            ("PS2", "Corrida de Exemplo (Europe).iso", "--ps2", "SLES_000.01"),
            ("PS2", "Aventura de Exemplo com um nome mesmo muito comprido (Europe).iso", "--ps2", "SLES_000.02"),
            ("PS2", "Jogo de Exemplo (Europe).iso", "--ps2", "SLES_000.03"),
            ("PS1", "Plataformas de Exemplo (Europe).bin", "--ps1", "SLES_000.04"),
            ("PS1", "RPG de Exemplo (Europe) (Disc 1).bin", "--ps1", "SLES_000.05"),
            ("PS1", "RPG de Exemplo (Europe) (Disc 2).bin", "--ps1", "SLES_100.05")):
        (files / "discos" / folder).mkdir(parents=True, exist_ok=True)
        path = files / "discos" / folder / name
        subprocess.run([*disc, str(path), kind, "--serial", serial, "--size-mb", "2"], check=True,
                       stdout=subprocess.DEVNULL)
        if kind == "--ps1":
            path.with_suffix(".cue").write_text(
                f'FILE "{name}" BINARY\n  TRACK 01 MODE2/2352\n    INDEX 01 00:00:00\n')
    # Another kind of image under a disc's name: it cannot be converted.
    (files / "discos/PS2/Imagem estragada.iso").write_bytes(bytes(3 << 20))
    png(files / "Capa-de-Exemplo-com-um-nome-mesmo-muito-comprido-para-a-linha.png", 90)
    (files / "vazia").mkdir()
    (files / "retirada").mkdir()


def consoles(root4, root5):
    """What both have from the start: folders of payloads, homebrew, a library."""
    for name in ("disable-updates.bin", "kernel-log-server-com-um-nome-mesmo-muito-comprido-v1.05-exemplo.bin"):
        (root4 / "data/payloads" / name).write_bytes(os.urandom(20000))
    (root4 / "data/GoldHEN/plugins").mkdir(parents=True)
    for name in ("game_patch.prx", "no_share_watermark.prx", "afr.prx"):
        (root4 / "data/GoldHEN/plugins" / name).write_bytes(os.urandom(4096))
    (root4 / "data/GoldHEN/config.ini").write_text("config")
    (root4 / "data/GoldHEN/plugins.ini").write_text(
        "[default]\n/data/GoldHEN/plugins/game_patch.prx=true\n/data/GoldHEN/plugins/afr.prx=false\n")
    (root4 / "data/vazia").mkdir(parents=True)
    (root4 / "data/lenta").mkdir(parents=True)
    (root4 / "data/partida").mkdir(parents=True)
    (root5 / "data/ps5_autoloader").mkdir(parents=True)
    for drive, name in (("mnt/usb0", "Aventura-de-Exemplo-com-um-nome-mesmo-muito-comprido.exfat"), ("data", "Jogo.ffpkg")):
        staging = root5 / drive / "orbislink/staging/aaaa1111"
        staging.mkdir(parents=True)
        (staging / f"{name}.orbislink-part").write_bytes(bytes(3 << 20))
    for name in ("etaHEN/payloads/shadowmountplus.elf", "ps5_autoloader/exemplo.elf", "ps5_autoloader/ausente-na-lista.elf",
                 "ps5_autoloader/exemplo-menu-com-um-nome-mesmo-muito-comprido-para-a-linha.elf"):
        (root5 / "data" / name).write_bytes(os.urandom(20000))
    (root5 / "data/etaHEN/config.ini").write_text("[Settings]\nlibhijacker_cheats=0\n" * 12)
    (root5 / "data/ps5_autoloader/autoload.txt").write_text(
        "exemplo.elf\n!3000\nexemplo-menu-com-um-nome-mesmo-muito-comprido-para-a-linha.elf\nem-falta.elf\n")
    for tid, name, version in (("PPSA00001", "Aplicação de Exemplo", "1.0.0"), ("PPSA00002", "Leitor de Exemplo", "0.3")):
        app_folder(root5 / "data/homebrew" / tid, tid, name, version)
    for tid, name, version in (("PPSA00003", "Jogo de Exemplo", "1.1.1"), ("PPSA00004", LONG, "1.1.0"),
                               ("PPSA00005", "Plataformas de Exemplo", "1.00")):
        app_folder(root5 / "data/OrbisLinkFPKG" / name.replace(":", " -"), tid, name, version)


def others(root):
    """What other devices keep on the console while they work on it (library/activity.h)."""
    def job(n, who, state, percent, title, title_id, op="install_pkg"):
        return {"id": f"{n:016x}", "op": op, "from": who, "state": state, "title": title, "titleId": title_id, "percent": percent,
                "bytes": 48 << 30, "paths": [], "target": ""}

    there = root / "data/orbislink/activity"
    there.mkdir(parents=True, exist_ok=True)
    for by, form, jobs in (
            ("aaaaaaaa", 1, [job(1, "tv", "sending", 42, LONG, "PPSA00011"), job(2, "phone-tv", "waiting", -1, "Jogo de Exemplo", "PPSA00012")]),
            ("bbbbbbbb", 1, [job(3, "pc", "installing", 97, LONG, "PPSA00013"), job(4, "pc", "removing", -1, LONG, "PPSA00014", "uninstall")]),
            ("cccccccc", 2, [])):
        (there / f"{by}.json").write_text(json.dumps(
            {"format": form, "by": by, "run": "00000001", "count": 1, "more": 0, "jobs": jobs, "history": []}))


def full(root4, root5, vault, cache, files, web):
    """The rest: games installed, captures, trophies, a decrypted save, the lists of cheats and payloads."""
    for tid, title in GAMES:
        pkg(root4 / "user/app" / tid / "app.pkg", title, tid)
    # One larger than any disk here: a copy of it does not fit.
    with open(root4 / "user/app/CUSA00001/app.pkg", "r+b") as big:
        big.truncate(8 << 40)
    pkg(root4 / "user/patch/CUSA00001/patch.pkg", LONG, "CUSA00001", "gp", "01.03")
    pkg(root4 / "user/addcont/CUSA00001/EXPANSAO00000001/ac.pkg", LONG, "CUSA00001", "ac")
    for n in range(14):
        png(root4 / f"user/av_contents/photo/{GAMES[n % 3][0]}/captura-{n:02d}-com-um-nome-comprido.png", n * 17)
    (root4 / "user/av_contents/video/CUSA00002").mkdir(parents=True)
    (root4 / "user/av_contents/video/CUSA00002/clipe.mp4").write_bytes(bytes(200000))
    for n in range(6):
        png(root5 / f"user/av_contents/thumbnails/photo/NPXS40087/NPXS40087/0/2026112{n}_213000_00.jpg.png", n * 29)
    for (user, name), done in zip(PLAYERS, (20, 9)):
        trophies(root4, user, name, done)
    for n, folder in enumerate(("Aventura de Exemplo", "Corrida de Exemplo com um nome de pasta mesmo muito comprido",
                                "Pasta sem save")):
        save = vault / "Decrypted" / folder
        (save / "sce_sys").mkdir(parents=True)
        (save / "save.dat").write_bytes(os.urandom(50000))
        if n < 2:
            (save / "sce_sys/param.sfo").write_bytes(build_sfo(
                {"TITLE_ID": GAMES[n + 1][0], "MAINTITLE": GAMES[n + 1][1], "SUBTITLE": "Capítulo 2",
                 "DETAIL": "Exemplo", "SAVEDATA_DIRECTORY": "SAVE0001",
                 "ACCOUNT_ID": (0x0123456789ABCDEF).to_bytes(8, "little")}))
            (save / "sce_sys/keystone").write_bytes(os.urandom(96))
    cheat_files(web)
    (cache / "payloads").mkdir(parents=True, exist_ok=True)
    (cache / "payloads/catalog.json").write_text(catalog())
    for n, key in enumerate(PICTURED.values()):  # one wide, as some are
        png(cache / f"payloads/pictures/{key}.png", 40 + n * 80, (128, 72) if n == 1 else (128, 128))
    emulator = files / "classics/emus/Jak v2"
    emulator.mkdir(parents=True, exist_ok=True)
    (emulator / "eboot.bin").write_bytes(os.urandom(4096))
    (emulator / "ps2-emu-compiler.self").write_bytes(os.urandom(4096))


def serve(host, web, actions, hold):
    """The proxy and the lists' server; a GET of one of `actions` does it (/full once). The rest
    waits while the file `hold` is there, 30 s at most. Its port."""
    def held():
        for _ in range(300):
            if not hold.exists():
                break
            time.sleep(0.1)

    class Handler(http.server.BaseHTTPRequestHandler):
        ready = False
        lock = threading.Lock()

        def log_message(self, *args):
            pass

        def do_CONNECT(self):
            held()
            self.send_error(502)

        def do_GET(self):
            path = web / self.path.lstrip("/")
            if self.path in actions:
                with Handler.lock:
                    if self.path != "/full" or not Handler.ready:
                        actions[self.path]()
                    Handler.ready = Handler.ready or self.path == "/full"
                body = b"ok"
            elif Handler.ready and path.is_file():
                held()
                body = path.read_bytes()
            else:
                held()
                return self.send_error(404)
            self.send_response(200)
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)

    server = http.server.ThreadingHTTPServer((host, 0), Handler)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    return server.server_address[1]


def nexhen(host, port):
    """nexHEN's package server, its queue with one item in each state (the mock console's follows real downloads)."""
    names = ("Jogo de Exemplo", LONG, "Corrida de Exemplo", "Pacote de Exemplo", "Puzzle de Exemplo", "Aventura de Exemplo")
    states = ("installing", "uploading", "waiting", "paused", "done", "error")
    queue = json.dumps({"deleteAfter": False, "items": [
        {"id": number, "label": name, "target": f"http://192.0.2.10/{number}.pkg", "state": state, "sent": 440, "size": 1000,
         "pct": 100.0 if state == "done" else 44.0, "msg": "No space left on device" if state == "error" else ""}
        for number, (name, state) in enumerate(zip(names, states), 1)]}).encode()

    class Handler(http.server.BaseHTTPRequestHandler):
        def log_message(self, *args):
            pass

        def do_GET(self):
            self.rfile.read(int(self.headers.get("Content-Length") or 0))
            self.send_response(200)
            self.send_header("Content-Type", "application/json")
            self.send_header("Content-Length", str(len(queue)))
            self.end_headers()
            self.wfile.write(queue)
        do_POST = do_GET

    threading.Thread(target=http.server.ThreadingHTTPServer((host, port), Handler).serve_forever, daemon=True).start()


# ShadowMountPlus's answers: more games than fit, one of each kind.
def shadowmount_answers(job=None):
    def game(number, name, kind, path, **more):
        return {"title_id": f"PPSA0000{number}", "title_name": name, "version": "01.000.000", "platform": "ps5",
                "source_type": kind, "path": path, "mounted": False, "installed_pkg": False, "can_uninstall": True,
                "can_manage_source": True, **more}
    shared = "/mnt/usb0/homebrew/colecao-de-exemplo-com-um-nome-mesmo-muito-comprido.exfat"
    return {
        "/api/v1/games": {"status": 0, "games": [
            game(3, "Jogo de Exemplo", "folder", "/mnt/usb0/homebrew/PPSA00003"),
            game(4, LONG, "exfat", shared, mounted=True), game(5, "Corrida de Exemplo", "exfat", shared, mounted=True),
            game(6, "Pacote de Exemplo", "pkg", "/user/app/PPSA00006", installed_pkg=True, can_manage_source=False),
            game(7, "Puzzle de Exemplo", "folder", "/data/homebrew/PPSA00007", can_uninstall=False)]},
        "/api/v1/storage": {"status": 0, "destinations": [
            {"path": "/mnt/usb0/homebrew", "filesystem": "exfatfs", "available_bytes": 600000000000, "read_only": False},
            {"path": "/mnt/ext1/homebrew", "filesystem": "exfatfs", "available_bytes": 0, "read_only": True},
            {"path": "/data/homebrew", "filesystem": "ufs", "available_bytes": 390000000000, "read_only": False}]},
        "/api/v1/settings": {"status": 0, "api_enabled": True, "allow_lan_access": True, "scan_paths": [
            "/data/homebrew", "/mnt/usb0/homebrew",
            "/mnt/ext1/uma-pasta-de-exemplo-com-um-nome-mesmo-muito-comprido/homebrew"]},
        "/api/v1/games/move": {"status": 0, "job_id": 7, "operation": "move", "state": "preparing", "active": True,
                               "title_id": "PPSA00003"},
        # A move: one asked for elsewhere (job 6), this app's (7) as it goes and as it fails.
        "/api/v1/games/storage/status": {
            "status": 0, "operation": "move", "title_id": "PPSA00003", "state": "transferring", "active": True,
            "cancellable": True, "progress_percent": 44, "processed_bytes": 21000000000, "total_bytes": 48000000000, **job}
        if job else {"status": 0, "job_id": 0, "state": "idle", "active": False}}
