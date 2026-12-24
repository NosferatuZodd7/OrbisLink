#!/usr/bin/env bash
# SPDX-License-Identifier: AGPL-3.0-or-later
#
# Puts the FFmpeg that OrbisLink for Windows is built with, and carries, in a
# new folder: bin, include, lib and its LICENSE.txt.
#
#   ./scripts/fetch-ffmpeg.sh <folder>
#
# The one place that says which FFmpeg it is: ci.yml and release.yml both run
# this. LGPL and shared, from a release branch of FFmpeg, built by
# github.com/BtbN/FFmpeg-Builds. Only a month's last build stays there (two
# years); a daily one is gone in two weeks, and its address with it.
#
# To change it: before each stable release, and when FFmpeg publishes a
# security fix. Take a month's last build, its SHA-256 from that release's
# checksums.sha256, and write the same version in THIRD_PARTY_NOTICES.md
# (tests/integration/run_fetch_ffmpeg.py compares them).
set -euo pipefail

BUILD=autobuild-2026-11-30-12-45
NAME=ffmpeg-n9.1-7-gb19b76de55-win64-lgpl-shared-9.1
SHA256=6a8af335105d39a89a4314b03d913e5e2d37a54301ba3c88e9d4a02b04fdced7
BASE="https://github.com/BtbN/FFmpeg-Builds/releases/download/$BUILD"

DEST="${1:-}"
[ -n "$DEST" ] || { echo "usage: $0 <folder>" >&2; exit 2; }
[ ! -e "$DEST" ] || { echo "FFmpeg: $DEST is already there" >&2; exit 2; }

WORK="$DEST.part"
rm -rf "$WORK"
mkdir -p "$WORK"
trap 'rm -rf "$WORK"' EXIT
curl -fsSL --retry 4 -o "$WORK/ffmpeg.zip" "$BASE/$NAME.zip" \
	|| { echo "FFmpeg: $BASE/$NAME.zip could not be downloaded" >&2; exit 1; }
GOT="$(sha256sum < "$WORK/ffmpeg.zip" | cut -d' ' -f1)"
[ "$GOT" = "$SHA256" ] || {
	echo "FFmpeg: $NAME.zip does not match its SHA-256, nothing was unpacked" >&2
	echo "  expected $SHA256" >&2
	echo "  got      $GOT" >&2
	exit 1
}
# The bash of a Windows runner has no unzip; the runner has 7-Zip.
if command -v unzip >/dev/null; then
	unzip -q "$WORK/ffmpeg.zip" -d "$WORK"
else
	7z x -y -bd -o"$WORK" "$WORK/ffmpeg.zip" >/dev/null
fi
mv "$WORK/$NAME" "$DEST"
echo "$NAME ($BUILD) in $DEST"
