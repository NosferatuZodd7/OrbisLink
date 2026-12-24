#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""scripts/fetch-ffmpeg.sh with a made-up download on this machine: the right
file is unpacked, and with one character of the SHA-256 changed none is. And
the version it names is the one THIRD_PARTY_NOTICES.md and both workflows use."""

import hashlib
import os
import re
import subprocess
import sys
import tempfile
import zipfile

ROOT = os.path.abspath(sys.argv[1])


def text(*path: str) -> str:
    with open(os.path.join(ROOT, *path), encoding="utf-8") as file:
        return file.read()


SCRIPT = text("scripts", "fetch-ffmpeg.sh")
BUILD, NAME, SHA256 = (re.search(rf"^{key}=(\S+)$", SCRIPT, re.M).group(1) for key in ("BUILD", "NAME", "SHA256"))


def fetch(work: str, sha: str) -> tuple[subprocess.CompletedProcess, str]:
    """The script itself, with another address and another SHA-256."""
    script = SCRIPT.replace(f"SHA256={SHA256}", f"SHA256={sha}")
    script = re.sub(r"^BASE=.*$", f'BASE="file://{work}"', script, flags=re.M)
    path, folder = os.path.join(work, "fetch.sh"), os.path.join(work, "ffmpeg-" + sha)
    with open(path, "w", encoding="utf-8") as file:
        file.write(script)
    return subprocess.run(["bash", path, folder], capture_output=True, text=True), folder


with tempfile.TemporaryDirectory(prefix="fetch-ffmpeg-") as work:
    package = os.path.join(work, NAME + ".zip")
    with zipfile.ZipFile(package, "w") as out:
        out.writestr(NAME + "/bin/avcodec-0.dll", "a DLL")
        out.writestr(NAME + "/LICENSE.txt", "its licence")
    with open(package, "rb") as file:
        right = hashlib.sha256(file.read()).hexdigest()

    run, folder = fetch(work, right)
    assert run.returncode == 0, run.stderr
    assert sorted(os.listdir(folder)) == ["LICENSE.txt", "bin"], os.listdir(folder)

    wrong = right[:-1] + ("0" if right[-1] != "0" else "1")
    run, folder = fetch(work, wrong)
    assert run.returncode != 0, "a file with another SHA-256 was taken"
    assert "does not match its SHA-256" in run.stderr and wrong in run.stderr and right in run.stderr, run.stderr
    assert not os.path.exists(folder) and not os.path.exists(folder + ".part"), os.listdir(work)

assert re.fullmatch(r"ffmpeg-n[\w.-]+-win64-lgpl-shared-[\d.]+", NAME), NAME + ": not an LGPL build of a release branch"
notices = text("THIRD_PARTY_NOTICES.md")
for word in (BUILD, NAME, SHA256):
    assert word in notices, "THIRD_PARTY_NOTICES.md does not name " + word
for workflow in ("ci.yml", "release.yml"):
    steps = text(".github", "workflows", workflow)
    assert "scripts/fetch-ffmpeg.sh" in steps and "FFmpeg-Builds" not in steps, workflow + " takes FFmpeg from elsewhere"
print("FFmpeg: only the file with the SHA-256 written down is used.")
