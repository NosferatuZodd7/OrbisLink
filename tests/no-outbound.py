#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""Runs a command (the app's self-test) and fails if it asks for the internet.

    no-outbound.py -- <command> ...

The app's web requests (the stores, the payload list, updates, covers) take
the proxy the environment names: here one of this script's own on 127.0.0.1,
which writes down what it is asked for and refuses it, so nothing leaves the
machine. (The consoles' own requests take no proxy; the tests' consoles are
at 192.0.2.x or 127.x.) Ends with "Outbound: none", or what was asked for and
exit 1. The command's output and exit code are passed through.
"""
import os
import socketserver
import subprocess
import sys
import threading

asked = set()


class Refuse(socketserver.BaseRequestHandler):
    def handle(self):
        request = self.request.recv(4096).split(b"\r\n", 1)[0].decode("latin-1")
        asked.add(" ".join(request.split()[:2]))
        self.request.sendall(b"HTTP/1.1 403 Forbidden\r\nContent-Length: 0\r\nConnection: close\r\n\r\n")


def main():
    if len(sys.argv) < 3 or sys.argv[1] != "--":
        sys.exit(__doc__)
    with socketserver.ThreadingTCPServer(("127.0.0.1", 0), Refuse) as proxy:
        threading.Thread(target=proxy.serve_forever, daemon=True).start()
        environment = {name: value for name, value in os.environ.items() if not name.lower().endswith("_proxy")}
        for name in ("http_proxy", "https_proxy", "all_proxy"):
            environment[name] = f"http://127.0.0.1:{proxy.server_address[1]}"
        code = subprocess.run(sys.argv[2:], env=environment).returncode
        proxy.shutdown()
    print("Outbound: " + (", ".join(sorted(asked)) or "none"))
    return code or (1 if asked else 0)


if __name__ == "__main__":
    sys.exit(main())
