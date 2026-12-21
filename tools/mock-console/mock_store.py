#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""A Homebrew Store of made-up apps (kind "hb-store" in the app's stores):
its store.db and each app's download count, so the store page has a list
to show where the real stores cannot (or must not) be reached.

    mock_store.py --host 127.0.0.1 --port 8810 [--print-port]

--port 0 lets the system choose; --print-port prints {"port": N} as JSON
on the first line once it answers.
"""
import argparse
import http.server
import json
import os
import sqlite3
import tempfile
import urllib.parse

APPS = [("CUSA90001", "Gestor de Ficheiros de Exemplo", "Copies folders between USB drives and the console.",
         "2.3.1", "4.1 MB", "Utility", "5.05+, ps5", 12400),
        ("CUSA90002", "Emulador de Exemplo", "Plays the classics of an old console.", "1.8.0", "22 MB", "Emulator",
         "5.05+, ps5", 9870),
        ("CUSA90003", "Leitor de Exemplo", "Plays music and video from a USB drive.", "0.9.4", "6.3 MB", "Media",
         "5.05+, ps5", 7210),
        ("CUSA90004", "Tema de Exemplo", "A dark theme for the home screen.", "1.1.0", "2.2 MB", "Theme", "9.00+",
         4100),
        ("CUSA90005", "Jogo Caseiro de Exemplo", "A small puzzle game.", "0.4.2", "38 MB", "HB Game", "9.00+", 3870),
        ("CUSA90006", "Mod de Exemplo", "A mod for a game.", "2.0.1", "1.4 MB", "Mod", "5.05+, ps5", 2540)]


def store_db():
    with tempfile.TemporaryDirectory() as work:
        path = os.path.join(work, "store.db")
        db = sqlite3.connect(path)
        db.execute("CREATE TABLE homebrews (id TEXT, name TEXT, package TEXT, desc TEXT, Author TEXT, version TEXT,"
                   " Size TEXT, apptype TEXT, pv TEXT, releaseddate TEXT, ps5_version TEXT)")
        for tid, name, desc, version, size, kind, pv, _ in APPS:
            db.execute("INSERT INTO homebrews VALUES (?,?,?,?,?,?,?,?,?,?,?)",
                       (tid, name, "/" + tid + ".pkg", desc, "Autor de Exemplo", version, size, kind, pv,
                        "2026-11-30", ""))
        db.commit()
        db.close()
        with open(path, "rb") as file:
            return file.read()


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--host", default="127.0.0.1")
    parser.add_argument("--port", type=int, default=8810)
    parser.add_argument("--print-port", action="store_true")
    arguments = parser.parse_args()
    database = store_db()
    counts = {app[0]: app[-1] for app in APPS}

    class Store(http.server.BaseHTTPRequestHandler):
        def do_GET(self):
            url = urllib.parse.urlparse(self.path)
            if url.path == "/store.db":
                body, kind = database, "application/octet-stream"
            elif url.path == "/download.php":
                tid = urllib.parse.parse_qs(url.query).get("tid", [""])[0]
                body, kind = json.dumps({"number_of_downloads": str(counts.get(tid, 0))}).encode(), "application/json"
            else:
                self.send_error(404)
                return
            self.send_response(200)
            self.send_header("Content-Type", kind)
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)

    server = http.server.ThreadingHTTPServer((arguments.host, arguments.port), Store)
    if arguments.print_port:
        print(json.dumps({"port": server.server_address[1]}), flush=True)
    server.serve_forever()


if __name__ == "__main__":
    main()
