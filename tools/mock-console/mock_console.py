#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""Fake console for testing OrbisLink without a PS4.

Starts two services that imitate what a PS4 with GoldHEN exposes:

* anonymous FTP server (port 2121 by default), with PASV/EPSV;
* the Remote Package Installer HTTP API (port 12800 by default), which
  really downloads the pkg from OrbisLink's HTTP server using Range requests,
  just as the console does.

The replies copy those of the original installer (flatz), including the
quirks that are not valid JSON: hexadecimal numbers without quotes and the
"exists" field as text.

With --nexhen the API port answers like nexHEN's package server instead,
and --nova-port adds a NOVA Bridge that only says hello (see nova-sdk's
docs/PROTOCOL.md).

Usage:
    python3 mock_console.py [--ftp-port 2121] [--api-port 12800]
                            [--root FOLDER] [--klog-port 3232] [--print-ports]
                            [--nexhen] [--nova-port 7710]
"""

from __future__ import annotations

import argparse
import base64
import functools
import hashlib
import http.client
import http.server
import io
import json
import os
import shutil
import socket
import socketserver
import stat
import struct
import sys
import tempfile
import threading
import time
import urllib.parse
import urllib.request

# ---------------------------------------------------------------- FTP

class FtpSession(threading.Thread):
    """One FTP control connection."""

    # Pause after each block received, to watch uploads in progress (--ftp-slow).
    upload_delay = 0.0
    # Pause after each block sent, to watch downloads in progress (--ftp-slow-download).
    download_delay = 0.0
    # Cuts the data connection once per file after this many bytes, to try
    # resuming (--ftp-drop-once).
    drop_after = 0
    dropped: set = set()
    # Cuts each download once after this many bytes and answers "426", as
    # GoldHEN's server does when a transfer breaks (--ftp-drop-download-once).
    drop_download_after = 0
    dropped_downloads: set = set()
    # Answers AVBL with the room left on the disk of the root (--ftp-avbl):
    # the consoles' servers do not.
    avbl = False
    # Offers MLSD in FEAT and answers it (--ftp-mlsd), as zftpd does; the
    # consoles' usual servers only have LIST.
    mlsd = False
    # Lists a folder of this name only after 3 s (--ftp-slow-folder).
    slow_folder = ""
    # Lists nothing while this file is there, 30 s at most (--ftp-hold).
    hold = ""
    # Refuses to list a folder of this name, as a console short of
    # connections does (--ftp-broken-folder).
    broken_folder = ""
    # As ftpsrv on a PS5 (--ftp-decrypts): a program (a SELF) is sent decrypted, and
    # listed with that size, until the connection says SELF, which turns it over.
    # Here "decrypted" is only its first 8 bytes replaced by the 4 of an ELF.
    decrypts = False
    # What it says on connecting (--ftp-greeting).
    greeting = "220 GoldHEN FTP Server (mock-console)"
    # The address the console listens on (--host): data connections too.
    host = "127.0.0.1"

    def __init__(self, conn: socket.socket, root: str) -> None:
        super().__init__(daemon=True)
        self.conn = conn
        self.root = os.path.abspath(root)
        self.cwd = "/"
        self.data_listener: socket.socket | None = None
        self.rename_from: str | None = None
        self.rest_offset = 0
        self.decrypting = FtpSession.decrypts

    # -- utilities ---------------------------------------------------
    def send(self, line: str) -> None:
        self.conn.sendall((line + "\r\n").encode("utf-8", "replace"))

    def local_path(self, remote: str) -> str:
        if not remote.startswith("/"):
            remote = self.cwd.rstrip("/") + "/" + remote
        parts: list[str] = []
        for part in remote.split("/"):
            if part in ("", "."):
                continue
            if part == "..":
                if parts:
                    parts.pop()
                continue
            parts.append(part)
        return os.path.join(self.root, *parts)

    def disk_of(self, local: str) -> str:
        """The disk a path is on, as the console has them: each /mnt/<name> is
        one (a USB drive, the extended storage), everything else another."""
        relative = os.path.relpath(local, self.root).replace(os.sep, "/").split("/")
        if len(relative) >= 2 and relative[0] == "mnt":
            return "mnt/" + relative[1]
        return "/"

    def open_data(self) -> socket.socket | None:
        if not self.data_listener:
            self.send("425 No data connection")
            return None
        self.data_listener.settimeout(15)
        try:
            data, _ = self.data_listener.accept()
        except OSError:
            self.send("425 Data connection failed")
            return None
        finally:
            self.data_listener.close()
            self.data_listener = None
        return data

    def make_passive(self) -> int:
        if self.data_listener:
            self.data_listener.close()
        listener = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        listener.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        listener.bind((self.host, 0))
        listener.listen(1)
        self.data_listener = listener
        return listener.getsockname()[1]

    def opened(self, path: str):
        """The file as this connection sends it."""
        handle = open(path, "rb")
        if self.decrypting and handle.read(4) in (b"\x4f\x15\x3d\x1d", b"\x54\x14\xf5\xee"):
            with handle:
                handle.seek(8)
                return io.BytesIO(b"\x7fELF" + handle.read())
        handle.seek(0)
        return handle

    def size_of(self, path: str) -> int:
        if not self.decrypting or not os.path.isfile(path):
            return os.path.getsize(path)
        with self.opened(path) as handle:
            return handle.seek(0, os.SEEK_END)

    def listing_line(self, path: str, name: str) -> str:
        stats = os.stat(path)
        # As they are: SITE CHMOD changes them, as on the consoles' servers.
        perms = stat.filemode(stats.st_mode)
        stamp = time.strftime("%b %d %H:%M", time.localtime(stats.st_mtime))
        return f"{perms}   1 ps4      ps4      {self.size_of(path):>12} {stamp} {name}"

    # -- lifecycle --------------------------------------------------
    def run(self) -> None:
        try:
            self.send(FtpSession.greeting)
            # A long greeting ("220-…") ends with a "220 " line, as RFC 959 has it.
            if FtpSession.greeting.startswith("220-"):
                self.send("220 Ready")
            buffer = b""
            while True:
                chunk = self.conn.recv(4096)
                if not chunk:
                    break
                buffer += chunk
                while b"\r\n" in buffer or b"\n" in buffer:
                    separator = b"\r\n" if b"\r\n" in buffer else b"\n"
                    raw, buffer = buffer.split(separator, 1)
                    # As ftpsrv: only the line's end goes, a space before it is a name's.
                    line = raw.decode("utf-8", "replace").rstrip("\r\n")
                    if not line:
                        continue
                    if not self.handle(line):
                        return
        except OSError:
            pass
        finally:
            if self.data_listener:
                self.data_listener.close()
            self.conn.close()

    def handle(self, line: str) -> bool:
        parts = line.split(" ", 1)
        command = parts[0].upper()
        argument = parts[1] if len(parts) > 1 else ""

        if command in ("USER", "PASS"):
            self.send("230 Logged in" if command == "PASS" else "331 Please specify the password")
        elif command == "SYST":
            self.send("215 UNIX Type: L8")
        elif command == "FEAT":
            self.send("211-Supported extensions")
            self.send(" SIZE")
            self.send(" REST STREAM")
            self.send(" PASV")
            if FtpSession.decrypts:
                self.send(" SELF")
            if FtpSession.mlsd:
                self.send(" MLSD")
                self.send(" MDTM")
            self.send("211 End")
        elif command == "OPTS":
            self.send("200 Ok")
        elif command == "TYPE":
            self.send("200 Type set")
        elif command == "PWD":
            self.send(f'257 "{self.cwd}" is the current folder')
        elif command == "CWD":
            target = argument if argument.startswith("/") else self.cwd.rstrip("/") + "/" + argument
            if os.path.isdir(self.local_path(target)):
                self.cwd = "/" + target.strip("/")
                self.send("250 Folder changed")
            else:
                self.send("550 No such folder")
        elif command == "CDUP":
            self.cwd = "/" + "/".join(self.cwd.strip("/").split("/")[:-1])
            self.send("250 Folder changed")
        elif command == "PASV":
            port = self.make_passive()
            self.send(f"227 Entering Passive Mode ({self.host.replace('.', ',')},{port >> 8},{port & 0xFF})")
        elif command == "EPSV":
            port = self.make_passive()
            self.send(f"229 Entering Extended Passive Mode (|||{port}|)")
        elif command in ("LIST", "NLST"):
            if FtpSession.slow_folder and FtpSession.slow_folder in (argument.strip() or self.cwd).split("/"):
                time.sleep(3)
            for _ in range(300):
                if not (FtpSession.hold and os.path.exists(FtpSession.hold)):
                    break
                time.sleep(0.1)
            if FtpSession.broken_folder and FtpSession.broken_folder in (argument.strip() or self.cwd).split("/"):
                self.send("425 Data connection failed")
                return True
            self.command_list(argument, names_only=command == "NLST")
        elif command == "MLSD" and FtpSession.mlsd:
            self.command_mlsd(argument)
        elif FtpSession.decrypts and (command == "SELF" or line.upper().startswith("SITE SELF")):
            self.decrypting = not self.decrypting
            self.send(f"200 SELF transfer mode {'enabled' if self.decrypting else 'disabled'}")
            print(f"FTP: SELF {'on' if self.decrypting else 'off'}", flush=True)
        elif command == "MTRW":
            # ftpsrv's own command (remounts /system writable): only said.
            self.send("200 /system remounted read-write")
        elif command == "SIZE":
            path = self.local_path(argument)
            if os.path.isfile(path):
                self.send(f"213 {self.size_of(path)}")
            else:
                self.send("550 No such file")
        elif command == "REST":
            try:
                self.rest_offset = int(argument)
                self.send(f"350 Restarting at {self.rest_offset}")
            except ValueError:
                self.send("501 Invalid offset")
        elif command == "RETR":
            self.command_retr(argument)
        elif command in ("STOR", "APPE"):
            self.command_stor(argument, append=command == "APPE")
        elif command == "DELE":
            path = self.local_path(argument)
            try:
                os.remove(path)
                self.send("250 File deleted")
            except OSError as error:
                self.send(f"550 {os.strerror(error.errno)}")
        elif command == "MKD":
            try:
                os.makedirs(self.local_path(argument), exist_ok=False)
                self.send(f'257 "{argument}" created')
            except OSError:
                self.send("550 Could not create")
        elif command == "RMD":
            try:
                os.rmdir(self.local_path(argument))
                self.send("250 Folder deleted")
            except OSError as error:
                # ftpsrv's words: "Directory not empty" for a folder, "Not a
                # directory" for a link, which its listing shows as a folder.
                self.send(f"550 {os.strerror(error.errno)}")
        elif command == "RNFR":
            self.rename_from = self.local_path(argument)
            self.send("350 Please specify the new name")
        elif command == "RNTO":
            if not self.rename_from:
                self.send("503 RNFR is missing")
            elif self.disk_of(self.rename_from) != self.disk_of(self.local_path(argument)):
                # As on a console: rename() cannot cross from one disk to
                # another (/data and a USB drive), and the server says so.
                self.send("550 Cross-device link")
                self.rename_from = None
            else:
                try:
                    os.replace(self.rename_from, self.local_path(argument))
                    self.send("250 Renamed")
                except OSError:
                    self.send("550 Could not rename")
                self.rename_from = None
        elif command == "SITE":
            parts = argument.split(" ", 2)
            if len(parts) == 3 and parts[0].upper() == "CHMOD":
                try:
                    os.chmod(self.local_path(parts[2]), int(parts[1], 8))
                    self.send("200 SITE CHMOD command ok")
                except (OSError, ValueError):
                    self.send("550 Could not change the permissions")
            else:
                self.send("500 SITE command not understood")
        elif command == "AVBL" and FtpSession.avbl:
            self.send(f"213 {shutil.disk_usage(self.root).free}")
        elif command == "NOOP":
            self.send("200 Ok")
        elif command == "QUIT":
            self.send("221 Goodbye")
            return False
        else:
            self.send("502 Command not supported")
        return True

    def command_list(self, argument: str, names_only: bool) -> None:
        if argument.startswith("-"):  # ignores flags like "-a"
            argument = ""
        path = self.local_path(argument or self.cwd)
        self.send("150 Opening data connection")
        data = self.open_data()
        if not data:
            return
        try:
            if os.path.isdir(path):
                for name in sorted(os.listdir(path)):
                    entry = os.path.join(path, name)
                    if not os.path.exists(entry):  # a link that leads nowhere
                        continue
                    line = name if names_only else self.listing_line(entry, name)
                    data.sendall((line + "\r\n").encode("utf-8", "replace"))
            self.send("226 Transfer complete")
        finally:
            data.close()

    def command_mlsd(self, argument: str) -> None:
        path = self.local_path(argument or self.cwd)
        if not os.path.isdir(path):
            self.send("550 No such folder")
            return
        self.send("150 Opening data connection")
        data = self.open_data()
        if not data:
            return
        try:
            for name in sorted(os.listdir(path)):
                if not os.path.exists(os.path.join(path, name)):  # a link that leads nowhere
                    continue
                stats = os.stat(os.path.join(path, name))
                kind = "dir" if stat.S_ISDIR(stats.st_mode) else "file"
                stamp = time.strftime("%Y%m%d%H%M%S", time.gmtime(stats.st_mtime))
                mode = oct(stats.st_mode & 0o777)[2:].rjust(3, "0")
                line = f"type={kind};size={self.size_of(os.path.join(path, name))};modify={stamp};UNIX.mode=0{mode}; {name}"
                data.sendall((line + "\r\n").encode("utf-8", "replace"))
            self.send("226 Transfer complete")
        finally:
            data.close()

    def command_retr(self, argument: str) -> None:
        path = self.local_path(argument)
        if not os.path.isfile(path):
            self.send("550 No such file")
            return
        self.send("150 Sending the file")
        data = self.open_data()
        if not data:
            return
        try:
            with self.opened(path) as handle:
                if self.rest_offset:
                    handle.seek(self.rest_offset)
                    self.rest_offset = 0
                cut = FtpSession.drop_download_after
                if cut and path not in FtpSession.dropped_downloads and handle.tell() < cut:
                    FtpSession.dropped_downloads.add(path)
                    data.sendall(handle.read(cut - handle.tell()))
                    data.close()
                    self.send("426 Connection closed; transfer aborted")
                    return
                if FtpSession.download_delay:
                    out = data.makefile("wb")
                    while True:
                        block = handle.read(64 * 1024)
                        if not block:
                            break
                        out.write(block)
                        out.flush()
                        time.sleep(FtpSession.download_delay)
                    out.close()
                else:
                    shutil.copyfileobj(handle, data.makefile("wb"))
            self.send("226 Transfer complete")
        finally:
            data.close()

    def command_stor(self, argument: str, append: bool) -> None:
        path = self.local_path(argument)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        self.send("150 Receiving the file")
        data = self.open_data()
        if not data:
            return
        mode = "ab" if (append or self.rest_offset) else "wb"
        self.rest_offset = 0
        drop = FtpSession.drop_after if path not in FtpSession.dropped else 0
        received = 0
        try:
            with open(path, mode) as handle:
                while True:
                    chunk = data.recv(65536)
                    if not chunk:
                        break
                    handle.write(chunk)
                    received += len(chunk)
                    if drop and received >= drop:
                        FtpSession.dropped.add(path)
                        data.setsockopt(socket.SOL_SOCKET, socket.SO_LINGER, struct.pack("ii", 1, 0))
                        handle.flush()
                        self.send("426 Connection closed; transfer aborted")
                        return
                    if FtpSession.upload_delay:
                        time.sleep(FtpSession.upload_delay)
            self.send("226 Transfer complete")
        finally:
            data.close()


class FtpServer(threading.Thread):
    most = 0  # connections at the same time, 0: any (--ftp-connections)

    def __init__(self, port: int, root: str, host: str = "127.0.0.1") -> None:
        super().__init__(daemon=True)
        self.root = root
        FtpSession.host = host
        self.listener = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        self.listener.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        self.listener.bind((host, port))
        self.listener.listen(8)
        self.port = self.listener.getsockname()[1]
        self.running = True
        self.sessions: list[FtpSession] = []

    def run(self) -> None:
        while self.running:
            try:
                conn, _ = self.listener.accept()
            except OSError:
                break
            self.sessions = [one for one in self.sessions if one.is_alive()]
            if 0 < FtpServer.most <= len(self.sessions):
                conn.sendall(b"421 Too many connections\r\n")
                conn.close()
                continue
            self.sessions.append(FtpSession(conn, self.root))
            self.sessions[-1].start()

    def stop(self) -> None:
        self.running = False
        try:
            self.listener.close()
        except OSError:
            pass


# ------------------------------------------------- API do instalador

def read_pkg_title(url: str) -> tuple[str, str]:
    """Reads TITLE/TITLE_ID from PARAM.SFO (param.json on a PS5) through Range
    requests, like the real installer, or from a package already on the console.

    The Remote Package Installer does exactly this before registering the task
    (pkg_setup_prerequisites in pkg.c): it pulls the header, finds entry
    0x1000 and reads PARAM.SFO. Here it lets the fake console return a
    realistic title — and exercises the local server's Range support.
    """
    def fetch(offset: int, size: int) -> bytes:
        if os.path.isfile(url):  # a package already on the console
            with open(url, "rb") as handle:
                handle.seek(offset)
                return handle.read(size)
        request = urllib.request.Request(url)
        request.add_header("Range", f"bytes={offset}-{offset + size - 1}")
        with urllib.request.urlopen(request, timeout=10) as response:
            return response.read()

    try:
        header = fetch(0, 0x2000)
        inner = 0
        # A PS5 package: its details are in a PS4-style container further in.
        if header[0:4] in (b"\x7fFIH", b"\x7fLIH"):
            inner = struct.unpack_from("<Q", header, 0x58 if header[1:2] == b"F" else 0x30)[0]
            header = fetch(inner, 0x2000)
        if header[0:4] != b"\x7fCNT":
            return ("", "")
        entry_count = struct.unpack_from(">I", header, 0x10)[0]
        table_offset = struct.unpack_from(">I", header, 0x18)[0]
        if entry_count > 4096:
            return ("", "")
        table = fetch(inner + table_offset, entry_count * 0x20)
        for index in range(entry_count):
            base = index * 0x20
            entry_id = struct.unpack_from(">I", table, base)[0]
            if entry_id == 0x2000:  # param.json (PS5)
                json_offset = struct.unpack_from(">I", table, base + 0x10)[0]
                json_size = struct.unpack_from(">I", table, base + 0x14)[0]
                params = json.loads(fetch(inner + json_offset, json_size).decode("utf-8"))
                localized = params.get("localizedParameters", {})
                language = localized.get("defaultLanguage", "en-US")
                title = (localized.get(language) or {}).get("titleName", "")
                return (title, params.get("titleId", ""))
            if entry_id != 0x1000:  # PARAM.SFO
                continue
            sfo_offset = struct.unpack_from(">I", table, base + 0x10)[0]
            sfo_size = struct.unpack_from(">I", table, base + 0x14)[0]
            sfo = fetch(inner + sfo_offset, sfo_size)
            if sfo[0:4] != b"\x00PSF":
                return ("", "")
            key_table = struct.unpack_from("<I", sfo, 0x08)[0]
            value_table = struct.unpack_from("<I", sfo, 0x0C)[0]
            count = struct.unpack_from("<I", sfo, 0x10)[0]
            values = {}
            for i in range(count):
                base_index = 0x14 + i * 0x10
                key_offset, _fmt, value_size, _max, value_offset = struct.unpack_from(
                    "<HHIII", sfo, base_index)
                key_start = key_table + key_offset
                key_end = sfo.index(b"\0", key_start)
                key = sfo[key_start:key_end].decode("utf-8", "replace")
                raw = sfo[value_table + value_offset:value_table + value_offset + value_size]
                values[key] = raw.split(b"\0")[0].decode("utf-8", "replace")
            return (values.get("TITLE", ""), values.get("TITLE_ID", ""))
    except Exception:  # noqa: BLE001 - the title is only cosmetic
        pass
    return ("", "")


class InstallerState:
    """Simulated install tasks."""

    def __init__(self, download_dir: str, chunk_size: int = 256 * 1024,
                 chunk_delay: float = 0.0, failing: str = "") -> None:
        self.download_dir = download_dir
        self.chunk_size = chunk_size
        self.chunk_delay = chunk_delay
        self.failing = failing
        self.lock = threading.Lock()
        self.tasks: dict[int, dict] = {}
        self.installed: dict[str, int] = {}
        self.next_id = 1

    def start_install(self, urls: list[str]) -> tuple[int, str]:
        with self.lock:
            task_id = self.next_id
            self.next_id += 1
            title, title_id = read_pkg_title(urls[0])
            if not title:
                title = os.path.splitext(os.path.basename(urls[0]))[0]
            task = {
                "id": task_id,
                "urls": urls,
                "transferred": 0,
                "length": 0,
                "error": 0,
                "title": title,
                "title_id": title_id,
                "paused": False,
                "stopped": False,
                "ranges": 0,
            }
            self.tasks[task_id] = task
        print(f"Installer: asked for {title} ({title_id}) at {urls[0]}", flush=True)
        threading.Thread(target=self._download, args=(task,), daemon=True).start()
        return task_id, task["title"]

    def _download(self, task: dict) -> None:
        destination = os.path.join(self.download_dir, f"task{task['id']}.pkg")
        try:
            if self.failing and task["title"] == self.failing:
                raise RuntimeError("made to fail (--fail)")
            for url in task["urls"]:
                # HEAD to learn the size, as the console does before pulling
                # the parts of the pkg.
                head = urllib.request.Request(url, method="HEAD")
                with urllib.request.urlopen(head, timeout=10) as response:
                    total = int(response.headers.get("Content-Length", "0"))
                    if response.headers.get("Accept-Ranges") != "bytes":
                        raise RuntimeError("server without Range support")
                with self.lock:
                    task["length"] += total

                offset = 0
                with open(destination, "ab") as output:
                    while offset < total:
                        if task["stopped"]:
                            return
                        while task["paused"]:
                            time.sleep(0.05)
                        end = min(offset + self.chunk_size, total) - 1
                        request = urllib.request.Request(url)
                        request.add_header("Range", f"bytes={offset}-{end}")
                        request.add_header("Accept-Encoding", "identity")
                        with urllib.request.urlopen(request, timeout=20) as response:
                            if response.status != 206:
                                raise RuntimeError(
                                    f"expected 206, got {response.status}")
                            chunk = response.read()
                        output.write(chunk)
                        offset += len(chunk)
                        if self.chunk_delay:
                            time.sleep(self.chunk_delay)
                        with self.lock:
                            task["transferred"] += len(chunk)
                            task["ranges"] += 1
            with self.lock:
                self.installed[task.get("title_id") or "CUSA00000"] = task["length"]
                task["path"] = destination
        except Exception as error:  # noqa: BLE001 - the console only returns a code
            with self.lock:
                task["error"] = 0x80020005  # ORBIS_KERNEL_ERROR_EIO
                task["message"] = str(error)


class TitanCoreHandler(http.server.BaseHTTPRequestHandler):
    """Answers like the Titan Core payload's web API (port 8097): GET
    /api/state lists the PS5 games installed here (PPSA), each going from
    "checking" to "building" to "ready" once it is first seen; POST
    /api/rescan is taken (204)."""
    protocol_version = "HTTP/1.1"
    seen: dict = {}
    rescans = 0

    def log_message(self, *args) -> None:  # noqa: D401 - quiet
        pass

    def _send(self, status: int, body: bytes = b"", kind: str = "application/json") -> None:
        self.send_response(status)
        self.send_header("Content-Type", kind)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Connection", "close")
        self.end_headers()
        if body:
            self.wfile.write(body)

    def do_GET(self) -> None:  # noqa: N802
        if self.path != "/api/state":
            self._send(404, b"not found", "text/plain")
            return
        games = []
        now = time.monotonic()
        with InstallerApiHandler.state.lock:
            installed = list(InstallerApiHandler.state.installed)
        for title_id in installed:
            if not title_id.upper().startswith("PPSA"):
                continue
            first = TitanCoreHandler.seen.setdefault(title_id, now)
            age = now - first
            status = "checking" if age < 2 else "building" if age < 6 else "ready"
            games.append({"title_id": title_id, "title_name": title_id, "status": status, "error": None,
                          "kind": "pkg", "path": f"/user/app/{title_id}/app.pkg"})
        self._send(200, json.dumps({"version": "1.0.0", "busy": False, "games": games}).encode())

    def do_POST(self) -> None:  # noqa: N802
        length = int(self.headers.get("Content-Length", "0") or 0)
        if length:
            self.rfile.read(length)
        if self.path == "/api/rescan":
            TitanCoreHandler.rescans += 1
            self._send(204)
            return
        self._send(404, b"not found", "text/plain")


class ShadowMountHandler(http.server.BaseHTTPRequestHandler):
    """Answers like ShadowMountPlus's API (port 10101, with LAN access on):
    every question is a POST. It names its version, one game, its drives and
    its settings; /api/v1/scan is counted."""
    protocol_version = "HTTP/1.1"
    scans = 0
    # A file of answers over these (--shadowmount-answers).
    answers_file = ""

    def log_message(self, *args) -> None:  # noqa: D401 - quiet
        pass

    # What it says of itself, with one made-up game on a USB drive.
    answers = {
        "/api/v1/version": {"status": 0, "api_version": 1, "shadowmount_version": "1.7",
                            "capabilities": ["list_games", "mount_game", "unmount_game", "uninstall_game",
                                             "move_game_source", "storage_job_status", "storage_job_cancel",
                                             "storage_space", "rescan"]},
        "/api/v1/games": {"status": 0, "games": [
            {"title_id": "PPSA00003", "title_name": "Jogo de Exemplo", "version": "01.000.000",
             "platform": "ps5", "source_type": "folder", "path": "/mnt/usb0/homebrew/PPSA00003",
             "mounted": False, "installed_pkg": False, "can_uninstall": True, "can_manage_source": True}]},
        "/api/v1/storage": {"status": 0, "destinations": [
            {"path": "/mnt/usb0/homebrew", "filesystem": "exfatfs", "available_bytes": 600000000000,
             "read_only": False},
            {"path": "/data/homebrew", "filesystem": "ufs", "available_bytes": 390000000000,
             "read_only": False}]},
        "/api/v1/settings": {"status": 0, "api_enabled": True, "allow_lan_access": True, "scan_paths": []},
        "/api/v1/games/storage/status": {"status": 0, "job_id": 0, "state": "idle", "active": False},
    }

    def do_POST(self) -> None:  # noqa: N802
        length = int(self.headers.get("Content-Length", "0") or 0)
        if length:
            self.rfile.read(length)
        ok = self.path == "/api/v1/scan"
        if ok:
            ShadowMountHandler.scans += 1
            print(f"ShadowMountPlus: scan asked ({ShadowMountHandler.scans})", flush=True)
        # Its API is asked with POST throughout; whatever else it is asked is taken.
        ok = ok or self.path.startswith("/api/v1/")
        answers = dict(ShadowMountHandler.answers)
        if ShadowMountHandler.answers_file:
            with open(ShadowMountHandler.answers_file, encoding="utf-8") as file:
                answers.update(json.load(file))
        body = json.dumps(answers.get(self.path, {"status": 0})).encode() if ok else b"not found"
        self.send_response(200 if ok else 404)
        self.send_header("Content-Type", "application/json" if ok else "text/plain")
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Connection", "close")
        self.end_headers()
        self.wfile.write(body)


class ProsperoManagerHandler(http.server.BaseHTTPRequestHandler):
    """Answers like the Prospero Manager payload's package API (port 7070):
    POST /api/pkg/install with {"path"} or {"url"} starts one install at a
    time; GET /api/pkg/status says how it went; GET /api/status names it and
    its version."""
    protocol_version = "HTTP/1.1"
    root = ""
    lock = threading.Lock()
    job = {"phase": "idle", "loaded": 0, "total": 0, "speed_bps": 0, "content_id": "",
           "title": "", "error": "", "has_staged_file": False}
    running = False
    # How long handing a package to the console takes (seconds).
    install_delay = 0.6
    # Paths and addresses it was asked to install.
    installed: list[str] = []

    def log_message(self, *args) -> None:
        pass

    def _json(self, body: dict, status: int = 200) -> None:
        payload = json.dumps(body).encode("utf-8")
        self.send_response(status)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(payload)))
        self.send_header("Connection", "close")
        self.end_headers()
        self.wfile.write(payload)

    def do_GET(self) -> None:  # noqa: N802
        if self.path.split("?")[0] == "/api/pkg/status":
            with ProsperoManagerHandler.lock:
                self._json(dict(ProsperoManagerHandler.job))
            return
        if self.path.split("?")[0] == "/api/status":
            self._json({"name": "Prospero Manager", "version": "1.2.1", "author": "mock",
                        "http_port": self.server.server_address[1], "ftp_port": 0, "elfldr_port": 0,
                        "uptime_seconds": 1, "instance_id": "mock", "privileged": True})
            return
        self._json({"error": "not found"}, 404)

    @staticmethod
    def _content_id(data: bytes) -> str:
        return data[0x40:0x64].split(b"\0")[0].decode("ascii", "replace") if len(data) >= 0x64 else ""

    def _work(self, path: str, url: str) -> None:
        cls = ProsperoManagerHandler
        try:
            if url:
                with urllib.request.urlopen(url, timeout=30) as response:
                    data = response.read()
                with cls.lock:
                    cls.job["loaded"] = cls.job["total"] = len(data)
                    cls.job["phase"] = "installing"
            else:
                local = os.path.join(cls.root, path.lstrip("/"))
                with open(local, "rb") as handle:
                    data = handle.read(0x1000)
            time.sleep(cls.install_delay)
            if data[:4] != b"\x7fCNT":
                raise ValueError("not a PKG file")
            with cls.lock:
                cls.job["phase"] = "queued"
                cls.job["content_id"] = self._content_id(data)
                cls.installed.append(url or path)
            print(f"Prospero Manager: install queued for {url or path}", flush=True)
        except Exception as error:  # noqa: BLE001
            with cls.lock:
                cls.job["phase"] = "error"
                cls.job["error"] = "the PKG service could not queue the install (error:install:0x80990015)" \
                    if isinstance(error, ValueError) else f"could not open the package: {error}"
        finally:
            with cls.lock:
                cls.running = False

    def do_POST(self) -> None:  # noqa: N802
        length = int(self.headers.get("Content-Length", "0"))
        raw = self.rfile.read(length).decode("utf-8") if length else "{}"
        if self.path.split("?")[0] != "/api/pkg/install":
            self._json({"error": "not found"}, 404)
            return
        try:
            request = json.loads(raw)
        except json.JSONDecodeError:
            request = {}
        path = request.get("path", "")
        url = request.get("url", "")
        if not path and not url:
            self._json({"error": "missing 'path' or 'url'"}, 400)
            return
        cls = ProsperoManagerHandler
        with cls.lock:
            if cls.running:
                self._json({"error": "a PKG install is already in progress"}, 409)
                return
            cls.running = True
            cls.job = {"phase": "downloading" if url else "installing", "loaded": 0, "total": 0,
                       "speed_bps": 0, "content_id": "", "title": "", "error": "", "has_staged_file": False}
        threading.Thread(target=self._work, args=(path, url), daemon=True).start()
        self._json({"ok": True, "started": True})


class InstallerApiHandler(http.server.BaseHTTPRequestHandler):
    state: InstallerState = None  # type: ignore[assignment]
    protocol_version = "HTTP/1.1"
    # Answers like etaHEN's DPI v2 (PS5) instead of Remote Package Installer.
    dpi_v2 = False
    # Or has OnionHEN's package installer page there, which takes no address.
    onionhen = False
    root = ""
    # Paths on the console DPI v2 was asked to install.
    installed_paths: list[str] = []

    def log_message(self, *args) -> None:  # silences the per-line log
        pass

    def _reply(self, body: str) -> None:
        payload = (body + "\n").encode("utf-8")
        self.send_response(200)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(payload)))
        self.send_header("Connection", "close")
        self.end_headers()
        self.wfile.write(payload)

    def _fail(self, code: int) -> None:
        # Real format: hexadecimal without quotes (deliberately not valid JSON).
        self._reply('{ "status": "fail", "error_code": 0x%08X }' % code)

    def _text(self, body: str, content_type: str = "text/plain") -> None:
        payload = body.encode("utf-8")
        self.send_response(200)
        self.send_header("Content-Type", content_type)
        self.send_header("Content-Length", str(len(payload)))
        self.send_header("Connection", "close")
        self.end_headers()
        self.wfile.write(payload)

    def do_GET(self) -> None:  # noqa: N802
        if InstallerApiHandler.dpi_v2:
            self._text("<!DOCTYPE html><html><head><title>etaHEN DPIv2</title></head></html>", "text/html")
            return
        if InstallerApiHandler.onionhen:
            self._text("<!doctype html><html lang=\"en\"><head><title>OnionHEN Package Installer</title></head></html>", "text/html")
            return
        self._reply('{ "status": "success" }')

    def _dpi_v2_post(self, raw: str) -> None:
        # A form with "url": an http:// address or a path on the console.
        if "application/x-www-form-urlencoded" not in self.headers.get("Content-Type", ""):
            # A JSON request is dropped without a reply, as libmicrohttpd does.
            self.close_connection = True
            return
        fields = urllib.parse.parse_qs(raw)
        url = (fields.get("url") or [""])[0]
        if not url:
            self._text("No data received")
            return
        if url.startswith("http://") or url.startswith("https://"):
            InstallerApiHandler.state.start_install([url])
        else:
            local = os.path.join(InstallerApiHandler.root, url.lstrip("/"))
            if not os.path.isfile(local):
                code = 0x8099001B  # SCE_BGFT_ERROR_PARAM_URI_NOENT
                self._text("FAILED: Install failed with error SCE_BGFT_ERROR_PARAM_URI_NOENT, code %d "
                           "(0x%X) for URL: %s" % (code - (1 << 32), code, url))
                return
            InstallerApiHandler.installed_paths.append(url)
            title_id = read_pkg_title(local)[1]
            if title_id:
                with InstallerApiHandler.state.lock:
                    InstallerApiHandler.state.installed[title_id] = os.path.getsize(local)
            print(f"DPI v2: installing {url}", flush=True)
        self._text(f"SUCCESS: Direct install console Task started for URL: {url}")

    def do_POST(self) -> None:  # noqa: N802
        length = int(self.headers.get("Content-Length", "0"))
        if InstallerApiHandler.dpi_v2:
            self._dpi_v2_post(self.rfile.read(length).decode("utf-8") if length else "")
            return
        if InstallerApiHandler.onionhen:
            self.rfile.read(length)
            self.send_error(404)
            return
        raw = self.rfile.read(length).decode("utf-8") if length else "{}"
        try:
            request = json.loads(raw)
        except json.JSONDecodeError:
            self._reply('{ "status": "fail", "error": "Invalid JSON format." }')
            return

        path = self.path.split("?")[0]
        state = InstallerApiHandler.state

        if path == "/api/install":
            if request.get("type") != "direct":
                self._fail(0x80020016)
                return
            packages = request.get("packages") or []
            if not packages:
                self._fail(0x80020016)
                return
            task_id, title = state.start_install(packages)
            self._reply(
                '{ "status": "success", "task_id": %d, "title": "%s" }' % (task_id, title))
        elif path == "/api/get_task_progress":
            task = state.tasks.get(int(request.get("task_id", -1)))
            if not task:
                self._fail(0x80020002)
                return
            with state.lock:
                self._reply(
                    '{ "status": "success", "bits": 0x1, "error": %d, "length": 0x%X, '
                    '"transferred": 0x%X, "length_total": 0x%X, "transferred_total": 0x%X, '
                    '"num_index": 0, "num_total": 1, "rest_sec": 0, "rest_sec_total": 0, '
                    '"preparing_percent": 100, "local_copy_percent": 0 }'
                    % (task["error"], task["length"], task["transferred"],
                       task["length"], task["transferred"]))
        elif path == "/api/is_exists":
            title_id = request.get("title_id", "")
            if title_id in state.installed:
                self._reply('{ "status": "success", "exists": "true", "size": 0x%X }'
                            % state.installed[title_id])
            else:
                self._reply('{ "status": "success", "exists": "false" }')
        elif path in ("/api/stop_task", "/api/pause_task", "/api/resume_task",
                      "/api/start_task", "/api/unregister_task"):
            task = state.tasks.get(int(request.get("task_id", -1)))
            if not task:
                self._fail(0x80020002)
                return
            if path == "/api/stop_task":
                task["stopped"] = True
            elif path == "/api/pause_task":
                task["paused"] = True
            elif path in ("/api/resume_task", "/api/start_task"):
                task["paused"] = False
            print(f"Installer: {path[5:]} {task['title']}", flush=True)
            self._reply('{ "status": "success" }')
        elif path == "/api/find_task":
            self._reply('{ "status": "success", "task_id": 1 }')
        elif path in ("/api/uninstall_game", "/api/uninstall_patch", "/api/uninstall_ac",
                      "/api/uninstall_theme"):
            title_id = request.get("title_id", "")
            content_id = request.get("content_id", "")
            state.installed.pop(title_id, None)
            # Its folders go too, as on a real console.
            user = os.path.join(self.root, "user")
            if path == "/api/uninstall_game" and title_id:
                for part in ("app", "appmeta", "patch"):
                    shutil.rmtree(os.path.join(user, part, title_id), ignore_errors=True)
            elif path == "/api/uninstall_patch" and title_id:
                shutil.rmtree(os.path.join(user, "patch", title_id), ignore_errors=True)
            elif path == "/api/uninstall_ac" and len(content_id) >= 20:
                # UP9000-CUSA00001_00-EXTRAPACK0000001: the title, then the label.
                shutil.rmtree(os.path.join(user, "addcont", content_id[7:16], content_id[20:]),
                              ignore_errors=True)
            self._reply('{ "status": "success" }')
        else:
            self.send_error(404, "Not Found")


class NexHenHandler(http.server.BaseHTTPRequestHandler):
    """Answers like nexHEN's package server (its pkg_server.cpp): /state lists
    the queue, every other route wants a POST (405, a JSON refusal), an
    unknown POST is 404 "not found", POST /api/install takes {"target"} (or
    the first of "packages") and queues it, with no task id, and POST /pause,
    /resume, /cancel, /retry, /remove (?id=) and /clear act on the queue and
    answer with it (an unknown id is ignored). GETs it refused are counted in
    `refused_gets`."""

    state: InstallerState = None  # type: ignore[assignment]
    protocol_version = "HTTP/1.1"
    targets: dict[int, str] = {}
    refused_gets: list[str] = []
    paths = "install"  # how an install from a path of its own disk goes (_install_path)
    install_seconds = 0.0  # and how long the console takes over it
    install_hold = ""  # it takes as long as this file is there (--install-hold)

    def log_message(self, *args) -> None:
        pass

    def _send(self, status: int, body: str, kind: str = "text/plain") -> None:
        payload = body.encode("utf-8")
        self.send_response(status)
        self.send_header("Content-Type", kind)
        self.send_header("Content-Length", str(len(payload)))
        self.send_header("Connection", "close")
        self.end_headers()
        self.wfile.write(payload)

    def _queue(self) -> str:
        items = []
        state = NexHenHandler.state
        with state.lock:
            for task_id, task in state.tasks.items():
                phase = task.get("phase") or ("error" if task["error"] else "done" if task.get("path")
                                              else "paused" if task["paused"]
                                              else "uploading" if task["transferred"] else "waiting")
                size = task["length"]
                items.append({"id": task_id, "label": task["title"], "target": NexHenHandler.targets.get(task_id, ""),
                              "state": phase, "sent": task["transferred"], "size": size,
                              "pct": (100.0 * task["transferred"] / size) if size else task.get("pct", 0.0),
                              "msg": task.get("message") or ("Handed to console" if task.get("path") and phase == "done"
                                                             and NexHenHandler.paths == "refuse-hand-over" else "")})
        return json.dumps({"deleteAfter": False, "items": items})

    def do_GET(self) -> None:  # noqa: N802
        path = self.path.split("?")[0]
        if path == "/":
            self._send(200, "<!DOCTYPE html><html><head><title>nexHEN</title></head></html>", "text/html")
        elif path == "/state":
            self._send(200, self._queue(), "application/json")
        else:
            NexHenHandler.refused_gets.append(path)
            print(f"nexHEN mock: refused GET {path}", file=sys.stderr, flush=True)
            self._send(405, json.dumps({"status": "fail", "error": "This request must be a POST"}),
                       "application/json")

    def _act(self, path: str) -> bool:
        """The queue's commands; False when `path` is not one."""
        query = urllib.parse.parse_qs(urllib.parse.urlsplit(self.path).query)
        try:
            item = int((query.get("id") or ["0"])[0])
        except ValueError:
            item = 0
        state = NexHenHandler.state
        with state.lock:
            task = state.tasks.get(item)
            finished = bool(task and (task["error"] or task.get("path") or task.get("phase") in ("done", "error")))
            if path == "/pause" and task and not finished:
                task["paused"] = True
            elif path == "/resume" and task:
                task["paused"] = False
            elif path == "/cancel" and task and task.get("phase") == "installing":
                task["cancel"] = True  # its worker sees to it, and takes it off the list
            elif path in ("/cancel", "/remove") and task:
                task["stopped"] = True
                task["paused"] = False
                del state.tasks[item]
            elif path == "/retry" and task and task["error"]:
                task["error"] = 0
                task["message"] = ""
            elif path == "/clear":
                for key in [key for key, value in state.tasks.items() if value["error"] or value.get("path")]:
                    del state.tasks[key]
            elif path not in ("/pause", "/resume", "/cancel", "/remove", "/retry"):
                return False
        self._send(200, self._queue(), "application/json")
        return True

    def do_POST(self) -> None:  # noqa: N802
        length = int(self.headers.get("Content-Length", "0"))
        raw = self.rfile.read(length).decode("utf-8") if length else ""
        path = self.path.split("?")[0]
        if path == "/state":
            self._send(200, self._queue(), "application/json")
            return
        if self._act(path):
            return
        if path != "/api/install":
            self._send(404, "not found")
            return
        try:
            request = json.loads(raw)
        except json.JSONDecodeError:
            request = {}
        target = request.get("target") or next(iter(request.get("packages") or []), "")
        if target.startswith("/") and target.lower().endswith(".pkg"):
            self._install_path(target)
            return
        if not (target.startswith("http://") or target.startswith("https://")):
            self._send(400, json.dumps({"status": "fail", "error": "Expected an absolute .pkg path or an http(s) link"}),
                       "application/json")
            return
        task_id, _ = NexHenHandler.state.start_install([target])
        NexHenHandler.targets[task_id] = target
        self._queued()

    def _queued(self) -> None:
        self._send(200, json.dumps({"status": "success", "message": "Queued", "already_queued": False}),
                   "application/json")

    def _install_path(self, target: str) -> None:
        """A path of its own disk is queued whatever happens next, and shows a percentage only. nexHEN looks at it once a
        second, and the console goes on by itself: it needs the file to the end, and only a /cancel that nexHEN still has in
        its list when it looks stops it. With --paths refuse it fails at its turn, as v1.50 did on a real PS5 (0x80B2150F);
        so does any path in /data, which the PS5 only takes as /user/data (ps5upload's and Kraken Mount's notes, not measured here);
        with hand-over and no-progress (v1.50's source) nexHEN soon stops following what the console goes on with.
        refuse-hand-over: refused, and what then comes over HTTP is handed over. fail: it ends for lack of room."""
        state = NexHenHandler.state
        local = os.path.join(InstallerApiHandler.root, (target[5:] if target.startswith("/user/data/") else target).lstrip("/"))
        title, title_id = read_pkg_title(local) if os.path.isfile(local) else ("", "")
        task = {"urls": [target], "transferred": 0, "length": 0, "error": 0, "title": title or os.path.basename(target),
                "title_id": title_id, "paused": False, "stopped": False, "ranges": 0, "phase": "waiting"}
        with state.lock:
            task_id = task["id"] = state.next_id
            state.next_id += 1
            state.tasks[task_id] = task
            NexHenHandler.targets[task_id] = target
        print(f"nexHEN: asked for {target}", flush=True)
        cancelled, ended = threading.Event(), threading.Event()

        def console() -> None:
            until = time.monotonic() + NexHenHandler.install_seconds
            hold = NexHenHandler.install_hold
            while (time.monotonic() < until or (hold and os.path.exists(hold))) and not cancelled.wait(0.05):
                if not os.path.exists(local):
                    print(f"console: {target} went while it was being installed", flush=True)
                    return
            fails = NexHenHandler.paths == "fail"
            if not cancelled.is_set():
                if not fails:
                    state.installed[title_id] = os.path.getsize(local)
                ended.set()
            print(f"console: {target} {'cancelled' if cancelled.is_set() else 'failed' if fails else 'installed'}", flush=True)

        def work() -> None:
            time.sleep(1)
            with state.lock:
                if task_id not in state.tasks:
                    return
                if NexHenHandler.paths.startswith("refuse") or not title_id or target.startswith("/data/"):
                    task.update(error=0x80B2150F, phase="error", message="Install failed to start")
                    with open(os.path.join(InstallerApiHandler.root, "data", "nexHEN", "logs", "daemon.txt"), "a",
                              encoding="utf-8") as log:
                        log.write(f"[PKG] InstallByPackage failed for {target}: 0x80B2150F\n")
                    print(f"nexHEN: {target} refused", flush=True)
                    return
                task["phase"] = "installing"
            print(f"nexHEN: {target} begun", flush=True)
            threading.Thread(target=console, daemon=True).start()
            for look in range(1, 1000):
                with state.lock:
                    if task_id not in state.tasks:
                        return  # taken off its list: it looks no more, and the console goes on
                    if task.get("cancel"):
                        cancelled.set()
                        del state.tasks[task_id]
                        return
                    if NexHenHandler.paths == "hand-over":
                        task.update(phase="done", message="Handed to console - watch Downloads for progress")
                    elif NexHenHandler.paths == "no-progress":
                        task.update(phase="error", message="No install progress reported")
                    elif ended.is_set() and NexHenHandler.paths == "fail":
                        task.update(error=0x80B21104, phase="error", message="Install failed: not enough space (0x80B21104)")
                    elif ended.is_set():
                        task.update(phase="done", pct=100.0)
                    else:
                        task["pct"] = min(99.0, 10.0 * look)
                    if task["phase"] != "installing":
                        return
                time.sleep(1)

        threading.Thread(target=work, daemon=True).start()
        self._queued()


class NovaBridge:
    """A NOVA Bridge that only says hello: the WebSocket upgrade on /nova/v1,
    then the `hello` event (nova-sdk's docs/PROTOCOL.md, §4.3). Nothing else
    of the protocol (no pairing, no requests)."""

    def __init__(self, port: int, host: str = "127.0.0.1") -> None:
        self.sock = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        self.sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        self.sock.bind((host, port))
        self.sock.listen(4)
        self.port = self.sock.getsockname()[1]
        self.running = True

    def start(self) -> None:
        threading.Thread(target=self._loop, daemon=True).start()

    def stop(self) -> None:
        self.running = False
        try:
            self.sock.close()
        except OSError:
            pass

    def _loop(self) -> None:
        while self.running:
            try:
                conn, _ = self.sock.accept()
            except OSError:
                return
            threading.Thread(target=self._serve, args=(conn,), daemon=True).start()

    @staticmethod
    def _serve(conn: socket.socket) -> None:
        with conn:
            conn.settimeout(5)
            request = b""
            try:
                while b"\r\n\r\n" not in request:
                    chunk = conn.recv(1024)
                    if not chunk:
                        return
                    request += chunk
            except OSError:
                return
            lines = request.decode("latin-1").split("\r\n")
            headers = {line.split(":", 1)[0].strip().lower(): line.split(":", 1)[1].strip()
                       for line in lines[1:] if ":" in line}
            key = headers.get("sec-websocket-key", "")
            if not lines[0].startswith("GET /nova/v1 ") or headers.get("upgrade", "").lower() != "websocket" or not key:
                conn.sendall(b"HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\nConnection: close\r\n\r\n")
                return
            accept = base64.b64encode(hashlib.sha1(
                (key + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11").encode()).digest()).decode()
            hello = json.dumps({
                "protocol": "nova.bridge", "version": "1.0", "type": "event", "event": "hello",
                "event_id": "e-mock-1", "schema": "1.0", "ts": "2026-12-11T10:00:00.000Z", "seq": 1,
                "source": "nova",
                "payload": {"server_nonce": os.urandom(16).hex(), "bridge_version": "0.0.0-mock",
                            "protocol_versions": ["1.0"], "provider": "mock"}}).encode()
            header = bytes([0x81, len(hello)]) if len(hello) < 126 else struct.pack("!BBH", 0x81, 126, len(hello))
            conn.sendall(("HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                          f"Sec-WebSocket-Accept: {accept}\r\n\r\n").encode() + header + hello)
            try:
                conn.recv(1024)  # the client's close frame, or its going
            except OSError:
                pass


class ThreadingHttpServer(socketserver.ThreadingMixIn, http.server.HTTPServer):
    daemon_threads = True
    allow_reuse_address = True



class DiscoveryServer:
    """Answers the Remote Play discovery request (987/UDP on the PS4).

    The format is an HTTP reply inside a datagram, as chiaki-ng parses it
    in lib/src/discovery.c: code 200 when the console is awake, 620 when it
    is in rest mode.
    """

    def __init__(self, port: int, state: str = "ready", name: str = "Living room PS4",
                 host: str = "127.0.0.1", ps5: bool = False) -> None:
        self.port = port
        self.state = state
        self.name = name
        self.ps5 = ps5
        # Only its own address: another fake console may answer on the next.
        self.host = host
        self._socket: socket.socket | None = None
        self._thread: threading.Thread | None = None
        self._running = False

    def start(self) -> None:
        self._socket = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self._socket.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        self._socket.bind((self.host, self.port))
        self.port = self._socket.getsockname()[1]
        self._running = True
        self._thread = threading.Thread(target=self._loop, daemon=True)
        self._thread.start()

    def stop(self) -> None:
        self._running = False
        if self._socket:
            self._socket.close()

    def _response(self) -> bytes:
        if self.state == "standby":
            lines = ["HTTP/1.1 620 Server Standby"]
        else:
            lines = ["HTTP/1.1 200 Ok"]
        lines += [
            "host-id:" + ("1122334455BB" if self.ps5 else "1122334455AA"),
            "host-type:" + ("PS5" if self.ps5 else "PS4"),
            f"host-name:{self.name}",
            "host-request-port:997",
            # chiaki-ng tells a PS5 by its discovery protocol version.
            "device-discovery-protocol-version:" + ("00030010" if self.ps5 else "00020020"),
            "system-version:" + ("09050001" if self.ps5 else "09000000"),
        ]
        if self.state == "ready" and not self.ps5:
            lines += ["running-app-name:Jogo de Exemplo", "running-app-titleid:CUSA00000"]
        return ("\r\n".join(lines) + "\r\n").encode("utf-8")

    def _loop(self) -> None:
        while self._running:
            try:
                data, addr = self._socket.recvfrom(2048)
            except OSError:
                return
            if not data or b"SRCH" not in data:
                continue
            try:
                self._socket.sendto(self._response(), addr)
            except OSError:
                pass


class PayloadLoader:
    """Payload loader port (the PS5's ELF loader on 9021, GoldHEN's
    BinLoader on 9090): takes a payload, says how big it was and, like the
    PS5's loader, hands what the "payload" prints back over the same
    connection before closing it."""

    def __init__(self, port: int, host: str = "127.0.0.1") -> None:
        self.port = port
        self.host = host
        self._socket: socket.socket | None = None
        self._running = False

    def start(self) -> None:
        self._socket = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        self._socket.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        self._socket.bind((self.host, self.port))
        self._socket.listen(4)
        self.port = self._socket.getsockname()[1]
        self._running = True
        threading.Thread(target=self._loop, daemon=True).start()

    def stop(self) -> None:
        self._running = False
        if self._socket:
            self._socket.close()

    def _loop(self) -> None:
        while self._running:
            try:
                conn, _ = self._socket.accept()
            except OSError:
                return
            threading.Thread(target=self._serve, args=(conn,), daemon=True).start()

    @staticmethod
    def _serve(conn: socket.socket) -> None:
        received = bytearray()
        # The sender keeps the connection open to hear back: the payload has
        # arrived once nothing more comes for a moment.
        conn.settimeout(0.6)
        try:
            while True:
                chunk = conn.recv(65536)
                if not chunk:
                    break
                received += chunk
        except socket.timeout:
            pass
        kind = "ELF" if received[:4] == b"\x7fELF" else "binary"
        try:
            conn.sendall(f"[loader] {kind} payload, {len(received)} bytes\n".encode())
            time.sleep(0.2)
            conn.sendall(b"payload: hello from the fake console\n")
        except OSError:
            pass
        conn.close()


class KlogServer:
    """Kernel log server (klogsrv and GoldHEN on 3232, etaHEN on 9081): no
    greeting and no framing, only the raw text of /dev/klog, written in
    small chunks that do not respect line ends (klogsrv reads 255 bytes at
    a time). Every client gets the same made-up kernel lines; with
    `drop_after` a client is cut after that many lines, to watch the
    reconnection."""

    LINES = [
        "[KERNEL] <118>sceSblACMgrIsAllowedSystemLevelDebugging: ok",
        "\x1b[0;32m[SceShellCore] app launched: CUSA00000\x1b[0m",
        "<118>[NET] link up 1000 Mbps full duplex",
        "<118>[AppMgr] sceSystemServiceLaunchApp returned 0x0",
        "<116>[Syscore] warning: low free memory in budget \"game\"",
        "<118>[SceVideoOut] 1920x1080 @ 60 Hz",
    ]

    def __init__(self, port: int, host: str = "127.0.0.1", interval: float = 0.5,
                 drop_after: int = 0) -> None:
        self.port = port
        self.host = host
        self.interval = interval
        self.drop_after = drop_after
        self._socket: socket.socket | None = None
        self._running = False

    def start(self) -> None:
        self._socket = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        self._socket.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        self._socket.bind((self.host, self.port))
        self._socket.listen(4)
        self.port = self._socket.getsockname()[1]
        self._running = True
        threading.Thread(target=self._loop, daemon=True).start()

    def stop(self) -> None:
        self._running = False
        if self._socket:
            self._socket.close()

    def _loop(self) -> None:
        while self._running:
            try:
                conn, _ = self._socket.accept()
            except OSError:
                return
            threading.Thread(target=self._serve, args=(conn,), daemon=True).start()

    def _serve(self, conn: socket.socket) -> None:
        sent = 0
        try:
            while self._running:
                line = self.LINES[sent % len(self.LINES)]
                data = f"{time.strftime('%H:%M:%S')} #{sent} {line}\n".encode()
                # Cut in two, as the real servers' small reads do.
                half = len(data) // 2
                conn.sendall(data[:half])
                time.sleep(0.02)
                conn.sendall(data[half:])
                sent += 1
                if self.drop_after and sent % self.drop_after == 0:
                    break
                time.sleep(self.interval)
        except OSError:
            pass
        conn.close()


def main() -> int:
    parser = argparse.ArgumentParser(description="Fake console for OrbisLink")
    parser.add_argument("--ftp-port", type=int, default=2121)
    parser.add_argument("--api-port", type=int, default=12800)
    parser.add_argument("--root", default=None, help="folder acting as the console file system")
    parser.add_argument("--host", default="127.0.0.1",
                        help="loopback address to listen on: 127.0.0.2 and so on make a second console")
    parser.add_argument("--slow", type=float, default=0.0, metavar="SECONDS",
                        help="delay per downloaded block (for demos)")
    parser.add_argument("--fail", default="", metavar="TITLE",
                        help="an install of the package with this title fails (to watch a failed job)")
    parser.add_argument("--ftp-slow-folder", default="", metavar="NAME",
                        help="takes 3 s to list a folder of this name (to watch one being read)")
    parser.add_argument("--ftp-connections", type=int, default=0, metavar="N",
                        help="the FTP server takes this many connections at the same time, and answers 421 to one more")
    parser.add_argument("--ftp-hold", default="", metavar="FILE",
                        help="lists nothing while this file is there, 30 s at most (to watch any list being read)")
    parser.add_argument("--ftp-broken-folder", default="", metavar="NAME",
                        help="refuses to list a folder of this name (to watch the error in the list)")
    parser.add_argument("--ftp-slow", type=float, default=0.0, metavar="SECONDS",
                        help="delay per uploaded block over FTP (to watch uploads in progress)")
    parser.add_argument("--ftp-slow-download", type=float, default=0.0, metavar="SECONDS",
                        help="delay per downloaded block over FTP (to watch copies to the PC in progress)")
    parser.add_argument("--ftp-drop-once", type=int, default=0, metavar="BYTES",
                        help="cuts each upload once after this many bytes (to try resuming)")
    parser.add_argument("--ftp-drop-download-once", type=int, default=0, metavar="BYTES",
                        help="cuts each download once after this many bytes with a 426 (to try resuming)")
    parser.add_argument("--ftp-mlsd", action="store_true",
                        help="offer MLSD (machine-readable listings) besides LIST")
    parser.add_argument("--ftp-avbl", action="store_true",
                        help="answers AVBL with the free space (the consoles' servers do not)")
    parser.add_argument("--ftp-decrypts", action="store_true",
                        help="sends programs decrypted until told SELF, as ftpsrv does on a PS5")
    parser.add_argument("--ftp-greeting", metavar="TEXT",
                        help="what the FTP server says on connecting (by default GoldHEN's, and no name on a PS5)")
    parser.add_argument("--discovery-port", type=int, default=0, metavar="PORT",
                        help="answers Remote Play discovery on this port "
                             "(987 is the real one, but needs privileges)")
    parser.add_argument("--discovery-state", default="ready", choices=["ready", "standby"],
                        help="state the fake console reports")
    parser.add_argument("--discovery-name", default="Living room PS4",
                        help="the console's name in the discovery reply")
    parser.add_argument("--discovery-ps5", action="store_true",
                        help="answer discovery as a PS5 (9302/UDP is the real port)")
    parser.add_argument("--loader-port", type=int, default=0, metavar="PORT",
                        help="takes payloads on this port and answers like the PS5's ELF loader")
    parser.add_argument("--dpi-v2", action="store_true",
                        help="answer on the API port like etaHEN's DPI v2 (PS5)")
    parser.add_argument("--onionhen", action="store_true",
                        help="answer on the API port with the page of OnionHEN's package installer (PS5)")
    parser.add_argument("--nexhen", action="store_true",
                        help="answer on the API port like nexHEN's package server (no Remote Package Installer API)")
    parser.add_argument("--paths", default="install", choices=["install", "fail", "refuse", "refuse-hand-over", "hand-over", "no-progress"],
                        help="with --nexhen: how an install from a path on the console goes; one over HTTP is done")
    parser.add_argument("--install-seconds", type=float, default=0.0, metavar="SECONDS",
                        help="with --nexhen: how long the console takes to install from a path")
    parser.add_argument("--install-hold", default="", metavar="FILE",
                        help="with --nexhen: an install from a path does not end while this file is there")
    parser.add_argument("--nova-port", type=int, default=-1, metavar="PORT",
                        help="a NOVA Bridge that answers the WebSocket upgrade and says hello (7710 is the real "
                             "one); 0 picks a free port")
    parser.add_argument("--no-api", action="store_true",
                        help="no installer on the API port (a PS5 without etaHEN's DPI v2)")
    parser.add_argument("--prospero-port", type=int, default=-1, metavar="PORT",
                        help="answers like the Prospero Manager payload's package API (7070 is the real one)")
    parser.add_argument("--titan-port", type=int, default=0, metavar="PORT",
                        help="answer like the Titan Core payload's web API (8097) on this port")
    parser.add_argument("--shadowmount-port", type=int, default=0, metavar="PORT",
                        help="answer like ShadowMountPlus's API (10101) on this port")
    parser.add_argument("--shadowmount-answers", default="", metavar="FILE",
                        help="JSON of what it says to each path, read again at every question, over its own answers")
    parser.add_argument("--klog-port", type=int, default=-1, metavar="PORT",
                        help="serve a made-up kernel log like klogsrv/GoldHEN (3232) or etaHEN (9081); "
                             "0 picks a free port")
    parser.add_argument("--klog-interval", type=float, default=0.5, metavar="SECONDS",
                        help="pause between kernel log lines")
    parser.add_argument("--klog-drop-after", type=int, default=0, metavar="LINES",
                        help="close each kernel log connection after this many lines")
    parser.add_argument("--print-ports", action="store_true",
                        help="prints the chosen ports as JSON and keeps running")
    arguments = parser.parse_args()

    root = arguments.root or tempfile.mkdtemp(prefix="orbislink-mock-")
    os.makedirs(os.path.join(root, "data", "pkg"), exist_ok=True)
    os.makedirs(os.path.join(root, "mnt", "usb0"), exist_ok=True)
    downloads = os.path.join(root, "data", "downloads")
    os.makedirs(downloads, exist_ok=True)

    FtpSession.upload_delay = arguments.ftp_slow
    FtpSession.download_delay = arguments.ftp_slow_download
    FtpSession.drop_after = arguments.ftp_drop_once
    FtpSession.drop_download_after = arguments.ftp_drop_download_once
    FtpSession.avbl = arguments.ftp_avbl
    FtpSession.mlsd = arguments.ftp_mlsd
    FtpSession.decrypts = arguments.ftp_decrypts
    # GoldHEN is never on a PS5: a console that greets as it is a PS4, whatever it is saved as.
    FtpSession.greeting = arguments.ftp_greeting or (
        "220 FTP Server (mock-console)" if arguments.dpi_v2 or arguments.discovery_ps5 else FtpSession.greeting)
    FtpSession.slow_folder = arguments.ftp_slow_folder
    FtpSession.hold = arguments.ftp_hold
    FtpServer.most = arguments.ftp_connections
    FtpSession.broken_folder = arguments.ftp_broken_folder
    ftp = FtpServer(arguments.ftp_port, root, arguments.host)
    ftp.start()

    if arguments.nexhen:
        # Its folder, and the daemon's log with its version line (made-up values).
        logs = os.path.join(root, "data", "nexHEN", "logs")
        os.makedirs(logs, exist_ok=True)
        with open(os.path.join(logs, "daemon.txt"), "w", encoding="utf-8") as log:
            log.write("[Daemon] v1.10 build 75 starting; IPC ports 9028 and 9030 (local)\n"
                      "[PKG] Package server listening\n")
        # Its settings, with the shell server turned on (made-up file).
        with open(os.path.join(root, "data", "nexHEN", "config.ini"), "w", encoding="utf-8") as config:
            config.write("[services]\nelfldr=true\nftpsrv=true\nklogsrv=true\nwebsrv=false\nshsrv=true\n"
                         "gdbsrv=false\nrpcsrv=false\n\n[overlay]\nenable=false\n")

    # What it fetches comes from its own address, as from a console's: the PC only gives a file to the one it is for.
    class FromHere(urllib.request.HTTPHandler):
        def http_open(self, request):
            return self.do_open(functools.partial(http.client.HTTPConnection, source_address=(arguments.host, 0)), request)

    urllib.request.install_opener(urllib.request.build_opener(FromHere))

    InstallerApiHandler.state = InstallerState(downloads, chunk_delay=arguments.slow, failing=arguments.fail)
    InstallerApiHandler.dpi_v2 = arguments.dpi_v2
    InstallerApiHandler.onionhen = arguments.onionhen
    InstallerApiHandler.root = root
    NexHenHandler.state = InstallerApiHandler.state
    NexHenHandler.paths = arguments.paths
    NexHenHandler.install_seconds = arguments.install_seconds
    NexHenHandler.install_hold = arguments.install_hold
    api = None
    if not arguments.no_api:
        api = ThreadingHttpServer((arguments.host, arguments.api_port),
                                  NexHenHandler if arguments.nexhen else InstallerApiHandler)
        threading.Thread(target=api.serve_forever, daemon=True).start()

    nova = None
    if arguments.nova_port >= 0:
        nova = NovaBridge(arguments.nova_port, arguments.host)
        nova.start()

    prospero = None
    if arguments.prospero_port >= 0:
        ProsperoManagerHandler.root = root
        prospero = ThreadingHttpServer((arguments.host, arguments.prospero_port), ProsperoManagerHandler)
        threading.Thread(target=prospero.serve_forever, daemon=True).start()

    titan = None
    if arguments.titan_port:
        titan = ThreadingHttpServer((arguments.host, arguments.titan_port), TitanCoreHandler)
        threading.Thread(target=titan.serve_forever, daemon=True).start()

    shadowmount = None
    if arguments.shadowmount_port:
        ShadowMountHandler.answers_file = arguments.shadowmount_answers
        shadowmount = ThreadingHttpServer((arguments.host, arguments.shadowmount_port), ShadowMountHandler)
        threading.Thread(target=shadowmount.serve_forever, daemon=True).start()

    discovery = None
    if arguments.discovery_port:
        discovery = DiscoveryServer(arguments.discovery_port, arguments.discovery_state,
                                    name=arguments.discovery_name, host=arguments.host,
                                    ps5=arguments.discovery_ps5)
        try:
            discovery.start()
        except PermissionError:
            print("No permission for the discovery port; Remote Play disabled.", flush=True)
            discovery = None

    loader = None
    if arguments.loader_port:
        loader = PayloadLoader(arguments.loader_port, arguments.host)
        loader.start()

    klog = None
    if arguments.klog_port >= 0:
        klog = KlogServer(arguments.klog_port, arguments.host, arguments.klog_interval,
                          arguments.klog_drop_after)
        klog.start()

    info = {"ftp_port": ftp.port, "api_port": api.server_address[1] if api else 0, "root": root}
    if prospero:
        info["prospero_port"] = prospero.server_address[1]
    if loader:
        info["loader_port"] = loader.port
    if discovery:
        info["discovery_port"] = discovery.port
    if klog:
        info["klog_port"] = klog.port
    if nova:
        info["nova_port"] = nova.port
    if arguments.print_ports:
        print(json.dumps(info), flush=True)
    else:
        print(f"Fake console: FTP on {arguments.host}:{info['ftp_port']}, "
              f"API on {arguments.host}:{info['api_port']} (root: {root})", flush=True)

    try:
        while True:
            time.sleep(0.5)
    except KeyboardInterrupt:
        pass
    finally:
        if api:
            api.shutdown()
        if prospero:
            prospero.shutdown()
        if titan:
            titan.shutdown()
        if shadowmount:
            shadowmount.shutdown()
        ftp.stop()
        if discovery:
            discovery.stop()
        if loader:
            loader.stop()
        if klog:
            klog.stop()
        if nova:
            nova.stop()
    return 0


if __name__ == "__main__":
    sys.exit(main())
