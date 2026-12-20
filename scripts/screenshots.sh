#!/usr/bin/env bash
# SPDX-License-Identifier: AGPL-3.0-or-later
#
# Generates the docs/images/ screenshots with the fake console, with no PS4 and
# no graphical environment (uses Xvfb). It is also the interface "smoke test":
# if the window does not open, the script fails.
#
#   sudo apt install xvfb iproute2
#   ./scripts/screenshots.sh [output-folder]
#
# Left unset, the options below change nothing: the README's pictures come out
# as always. A design review sets them to see the rest:
#   ORBISLINK_SHOTS_OUT    the output folder, when it is not the first argument
#   ORBISLINK_SHOTS_THEME  dark, glass, light, orbit-graphite or orbit-indigo
#   ORBISLINK_SHOTS_LANG   en or pt_PT
#   ORBISLINK_SHOTS_SIZE   the window, as 1920x1080 (1280x800 without it)
#   ORBISLINK_SHOTS_SCALE  QT_SCALE_FACTOR: at 1.5 a 1280x800 window makes a
#                          1920x1200 picture
#   ORBISLINK_SHOTS_EXTRA  1: also the states the README does not show, from
#                          30- on (scripts/screenshots-extra.sh)
#   ORBISLINK_SHOTS_ONLY   only the pictures whose name matches (grep -E)
#   ORBISLINK_SHOTS_LAYOUT 1: beside each picture, NAME.layout.txt: controls
#                          that outgrow their card, are covered or cut, cut
#                          text, odd sizes (src/orbislink/qt/layout_report.h;
#                          "clean" if none). The run then FAILS on any fault
#                          not in tests/layout-known-faults.txt
#                          (scripts/check-layout-reports.py); CI sets it.
#   ORBISLINK_DISPLAY      the X display (:97); "auto" takes a free one, for
#                          several runs at the same time
#   ORBISLINK_BUILD_DIR    where orbislink-gui was built (build/)
# A size and the extra states load the interface from qml/orbislink (or
# ORBISLINK_QML_DIR) with scripts/screenshots-driver.qml added to it, instead
# of the copy built into the program.
set -euo pipefail

REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
OUT="${1:-${ORBISLINK_SHOTS_OUT:-$REPO/docs/images}}"
THEME="${ORBISLINK_SHOTS_THEME:-}"
LANGUAGE="${ORBISLINK_SHOTS_LANG:-}"
SIZE="${ORBISLINK_SHOTS_SIZE:-}"
SCALE="${ORBISLINK_SHOTS_SCALE:-}"
EXTRA="${ORBISLINK_SHOTS_EXTRA:-}"
ONLY="${ORBISLINK_SHOTS_ONLY:-}"
LAYOUT="${ORBISLINK_SHOTS_LAYOUT:-}"

# The pictures show example addresses (RFC 5737), never loopback: the fake
# consoles, this PC's server and the app run in a network namespace of their
# own, where the PS4 (192.0.2.10), the PS5 (192.0.2.24) and this PC (192.0.2.2)
# are local addresses. Nothing in it reaches the internet, so the homebrew
# store and the payload list say they could not be read.
PC_IP=192.0.2.2 PS4_IP=192.0.2.10 PS5_IP=192.0.2.24
if [ -z "${ORBISLINK_SHOTS_NETNS:-}" ]; then
	if command -v ip >/dev/null && unshare -rn true 2>/dev/null; then
		exec env ORBISLINK_SHOTS_NETNS=1 unshare -rn bash "$0" "$@"
	fi
	# Without it only the smoke test runs, on loopback, and never into docs/images.
	if [ "$(realpath -m "$OUT")" = "$(realpath "$REPO/docs/images")" ]; then
		echo "docs/images needs a network namespace (unshare -rn) and ip (iproute2)." >&2
		exit 1
	fi
	echo "warning: no network namespace; the fake consoles are on loopback." >&2
	PC_IP=127.0.0.1 PS4_IP=127.0.0.1 PS5_IP=127.0.0.2
else
	ip link set lo up
	for address in "$PC_IP" "$PS4_IP" "$PS5_IP"; do
		ip addr add "$address/32" dev lo
	done
fi
BUILD="${ORBISLINK_BUILD_DIR:-$REPO/build}"
GUI="$BUILD/orbislink-gui"
DISPLAY_NUM="${ORBISLINK_DISPLAY:-:97}"
WORK="$(mktemp -d)"
CONSOLE="$WORK/console"
CONSOLE5="$WORK/console5"
CONFIG="$WORK/config"
# This PC's home for the app: Desktop, Downloads and Documents are places
# in the games library.
DEMO_HOME="$WORK/home"

[ -x "$GUI" ] || { echo "$GUI is missing — build first (cmake --build build)." >&2; exit 1; }
command -v Xvfb >/dev/null || { echo "Xvfb is missing (apt install xvfb)." >&2; exit 1; }

mkdir -p "$OUT" "$CONSOLE/data/pkg" "$CONSOLE/data/GoldHEN" "$CONFIG/orbislink" \
	"$DEMO_HOME/Desktop" "$DEMO_HOME/Downloads" "$DEMO_HOME/Documents"

cleanup() {
	[ -n "${MOCK_PID:-}" ] && kill "$MOCK_PID" 2>/dev/null || true
	[ -n "${MOCK5_PID:-}" ] && kill "$MOCK5_PID" 2>/dev/null || true
	[ -n "${STORE_PID:-}" ] && kill "$STORE_PID" 2>/dev/null || true
	[ -n "${XVFB_PID:-}" ] && kill "$XVFB_PID" 2>/dev/null || true
	[ -z "${DISPLAY_LOCK:-}" ] || rm -rf "$DISPLAY_LOCK"
	rm -rf "$WORK"
}
trap cleanup EXIT

# Made-up games and apps only (example names, CUSA00000-style title IDs), with
# no icons; the payloads and plugins keep the real tools' file names, which
# the app recognises.
pkg() { # <out> <title> <content id> [category] [version] [icon] [padding]
	local icon=(--no-icon)
	[ -n "${6:-}" ] && [ -s "$6" ] && icon=(--icon "$6")
	python3 "$REPO/tools/mock-console/make_test_pkg.py" "$1" --title "$2" --content-id "$3" \
		--category "${4:-gd}" --app-version "${5:-01.00}" "${icon[@]}" --padding "${7:-300000}" >/dev/null
}

echo "==> demo pkgs"
pkg "$WORK/jogo.pkg" "Jogo de Exemplo" "EP0000-CUSA00000_00-JOGODEEXEMPLO000" gd 01.00 "" 6000000
pkg "$WORK/patch.pkg" "Jogo de Exemplo" "EP0000-CUSA00000_00-JOGODEEXEMPLO000" gp 01.05 "" 2500000
pkg "$WORK/dlc.pkg" "Jogo de Exemplo: Expansão" "EP0000-CUSA00000_00-JOGODEEXEMPLODLC" ac 01.00 "" 1500000
pkg "$CONSOLE/data/pkg/App-de-Exemplo.pkg" "App de Exemplo" "UP0000-CUSA00009_00-APPDEEXEMPLO0000" \
	gd 01.00 "" 900000
pkg "$CONSOLE/data/pkg/Jogo-Patch-1.05.pkg" "Jogo de Exemplo" "EP0000-CUSA00000_00-JOGODEEXEMPLO000" \
	gp 01.05 "" 2400000
echo "config" > "$CONSOLE/data/GoldHEN/config.ini"

echo "==> the PS4's saves and payloads"
# Saves of made-up games, as a PS4 keeps them (random bytes, made-up accounts).
python3 "$REPO/tools/mock-console/make_test_saves.py" "$CONSOLE" >/dev/null
# GoldHEN's payload and plugin folders, with real payload and plugin names
# (the files are stand-ins).
mkdir -p "$CONSOLE/data/GoldHEN/payloads" "$CONSOLE/data/payloads" "$CONSOLE/data/GoldHEN/plugins"
for file in GoldHEN/payloads/goldhen.bin payloads/app2usb.bin payloads/disable-updates.bin \
	payloads/history-blocker.bin payloads/kernel-dumper.bin payloads/rif-renamer.bin \
	GoldHEN/plugins/game_patch.prx GoldHEN/plugins/no_share_watermark.prx GoldHEN/plugins/afr.prx; do
	head -c 20000 /dev/urandom > "$CONSOLE/data/$file"
done
printf '[default]\n/data/GoldHEN/plugins/game_patch.prx=true\n/data/GoldHEN/plugins/no_share_watermark.prx=true\n/data/GoldHEN/plugins/afr.prx=false\n' \
	> "$CONSOLE/data/GoldHEN/plugins.ini"

echo "==> the PS5: etaHEN, the autoloader, homebrew apps"
mkdir -p "$CONSOLE5/data/etaHEN/payloads" "$CONSOLE5/data/ps5_autoloader"
echo "config" > "$CONSOLE5/data/etaHEN/config.ini"
for file in etaHEN/payloads/shadowmountplus.elf ps5_autoloader/kstuff.elf ps5_autoloader/shadowmountplus.elf; do
	head -c 20000 /dev/urandom > "$CONSOLE5/data/$file"
done
printf 'kstuff.elf\n!3000\nshadowmountplus.elf\n' > "$CONSOLE5/data/ps5_autoloader/autoload.txt"
# Made-up homebrew: two installed, four in the library folder as app folders,
# beside a PS4 package.
python3 - "$CONSOLE5/data" <<'PY'
import json, os, sys
data = sys.argv[1]
def app(folder, title_id, name, version):
    os.makedirs(os.path.join(folder, "sce_sys"), exist_ok=True)
    with open(os.path.join(folder, "eboot.bin"), "wb") as f:
        f.write(os.urandom(4096))
    with open(os.path.join(folder, "sce_sys", "param.json"), "w") as f:
        json.dump({"titleId": title_id, "contentVersion": version,
                   "localizedParameters": {"defaultLanguage": "en-US",
                                           "en-US": {"titleName": name}}}, f)
app(os.path.join(data, "homebrew", "PPSA00001"), "PPSA00001", "App de Exemplo", "1.0.0")
app(os.path.join(data, "homebrew", "PPSA00002"), "PPSA00002", "Leitor de Exemplo", "0.3")
for title_id, name, version in (("PPSA00003", "Jogo de Exemplo", "1.1.1"),
                                ("PPSA00004", "Aventura de Exemplo", "1.1.0"),
                                ("PPSA00005", "Plataformas de Exemplo", "1.00"),
                                ("PPSA00006", "Emulador de Exemplo", "0.9")):
    app(os.path.join(data, "OrbisLinkFPKG", name), title_id, name, version)
PY
pkg "$CONSOLE5/data/OrbisLinkFPKG/App-de-Exemplo.pkg" "App de Exemplo" \
	"UP0000-CUSA00009_00-APPDEEXEMPLO0000" gd 01.00
pkg "$DEMO_HOME/Downloads/App-de-Exemplo.pkg" "App de Exemplo" \
	"UP0000-CUSA00009_00-APPDEEXEMPLO0000" gd 01.00

echo "==> demo discs and stand-ins for the downloaded emulator files"
GAMES="$WORK/games"
mkdir -p "$GAMES/PS2" "$GAMES/PS1" "$WORK/classics/emus/Jak v2"
DISC="$REPO/tools/mock-console/make_test_disc.py"
# Made-up names and serials, on stand-in discs; no cover is fetched
# (ORBISLINK_NO_COVER_DOWNLOADS, below).
python3 "$DISC" "$GAMES/PS2/Corrida de Exemplo (Europe).iso" --ps2 --serial SLES_000.01 --size-mb 6
python3 "$DISC" "$GAMES/PS2/Aventura de Exemplo (Europe).iso" --ps2 --serial SLES_000.02 --size-mb 5
python3 "$DISC" "$GAMES/PS2/Jogo de Exemplo (Europe).iso" --ps2 --serial SLES_000.03 --size-mb 4
python3 "$DISC" "$GAMES/PS1/Plataformas de Exemplo (Europe).bin" --ps1 --serial SLES_000.04 --size-mb 3
printf 'FILE "Plataformas de Exemplo (Europe).bin" BINARY\n  TRACK 01 MODE2/2352\n    INDEX 01 00:00:00\n' \
	> "$GAMES/PS1/Plataformas de Exemplo (Europe).cue"
python3 "$DISC" "$GAMES/PS1/RPG de Exemplo (Europe) (Disc 1).bin" --ps1 --serial SLES_000.05 --size-mb 2
head -c 4096 /dev/urandom > "$WORK/classics/emus/Jak v2/eboot.bin"
head -c 4096 /dev/urandom > "$WORK/classics/emus/Jak v2/ps2-emu-compiler.self"
# The app would download the real ones (as easy-ps2-fpkg does); this
# points it at the stand-ins instead.
export ORBISLINK_CLASSICS_ASSETS="$WORK/classics"
export ORBISLINK_NO_COVER_DOWNLOADS=1

# The screen holds the window at its scale; 1400x900 as always without either.
SCREEN=1400x900
if [ -n "$SIZE$SCALE" ]; then
	SCREEN="$(python3 -c 'import math, sys
w, h = (sys.argv[1] or "1280x800").split("x"); f = float(sys.argv[2] or 1)
print("%dx%d" % (math.ceil(int(w) * f) + 120, math.ceil(int(h) * f) + 100))' "$SIZE" "$SCALE")"
fi
[ -z "$SCALE" ] || export QT_SCALE_FACTOR="$SCALE"
if [ "$DISPLAY_NUM" = auto ]; then
	# Not Xvfb's -displayfd: in a network namespace of its own every run is
	# given :0, and the last to start takes the socket in /tmp from the
	# others. A folder per display says whose it is; one left by a run that
	# is gone is taken over.
	for number in $(seq 100 599); do
		lock="/tmp/.orbislink-shots-display-$number"
		if [ -d "$lock" ] && ! kill -0 "$(cat "$lock/pid" 2>/dev/null)" 2>/dev/null; then
			rm -rf "$lock"
		fi
		if [ ! -e "/tmp/.X11-unix/X$number" ] && mkdir "$lock" 2>/dev/null; then
			echo $$ > "$lock/pid"
			DISPLAY_LOCK="$lock"
			break
		fi
	done
	[ -n "${DISPLAY_LOCK:-}" ] || { echo "No free X display from :100 to :599." >&2; exit 1; }
	DISPLAY_NUM=":$number"
fi
Xvfb "$DISPLAY_NUM" -screen 0 "${SCREEN}x24" >/dev/null 2>&1 &
XVFB_PID=$!
echo "==> Xvfb on $DISPLAY_NUM"

echo "==> fake console"
# Port 987 is Remote Play discovery's real one; if there are no
# privileges to open it, the fake console carries on without it.
python3 "$REPO/tools/mock-console/mock_console.py" --host "$PS4_IP" --ftp-port 2121 --api-port 12800 \
	--discovery-port 987 --discovery-name "Sala PS4" --root "$CONSOLE" --slow 0.5 > "$WORK/mock.log" 2>&1 &
MOCK_PID=$!
# The PS5 beside it: etaHEN's FTP and DPI v2.
python3 "$REPO/tools/mock-console/mock_console.py" --host "$PS5_IP" --ftp-port 1337 \
	--api-port 12800 --dpi-v2 --discovery-port 9302 --discovery-ps5 --discovery-name "Quarto PS5" \
	--root "$CONSOLE5" > "$WORK/mock5.log" 2>&1 &
MOCK5_PID=$!
# A Homebrew Store of made-up apps on this PC's address (its store.db and
# each app's download count), so the store page has a list to show where
# the real stores cannot be reached.
STORE_URL="http://$PC_IP:8810"
python3 - "$WORK/store.db" <<'PY'
import sqlite3, sys
db = sqlite3.connect(sys.argv[1])
db.execute("CREATE TABLE homebrews (id TEXT, name TEXT, package TEXT, desc TEXT, Author TEXT, version TEXT,"
           " Size TEXT, apptype TEXT, pv TEXT, releaseddate TEXT, ps5_version TEXT)")
apps = [("CUSA90001", "Gestor de Ficheiros de Exemplo", "Copies folders between USB drives and the console.",
         "2.3.1", "4.1 MB", "Utility", "5.05+, ps5"),
        ("CUSA90002", "Emulador de Exemplo", "Plays the classics of an old console.", "1.8.0", "22 MB", "Emulator", "5.05+, ps5"),
        ("CUSA90003", "Leitor de Exemplo", "Plays music and video from a USB drive.", "0.9.4", "6.3 MB", "Media", "5.05+, ps5"),
        ("CUSA90004", "Tema de Exemplo", "A dark theme for the home screen.", "1.1.0", "2.2 MB", "Theme", "9.00+"),
        ("CUSA90005", "Jogo Caseiro de Exemplo", "A small puzzle game.", "0.4.2", "38 MB", "HB Game", "9.00+"),
        ("CUSA90006", "Mod de Exemplo", "A mod for a game.", "2.0.1", "1.4 MB", "Mod", "5.05+, ps5")]
for tid, name, desc, version, size, kind, pv in apps:
    db.execute("INSERT INTO homebrews VALUES (?,?,?,?,?,?,?,?,?,?,?)",
               (tid, name, "/" + tid + ".pkg", desc, "Autor de Exemplo", version, size, kind, pv, "2026-11-30", ""))
db.commit()
PY
python3 - "$PC_IP" 8810 "$WORK/store.db" > "$WORK/store.log" 2>&1 <<'PY' &
import http.server, json, sys, urllib.parse
counts = {"CUSA90001": 12400, "CUSA90002": 9870, "CUSA90003": 7210, "CUSA90004": 4100,
          "CUSA90005": 3870, "CUSA90006": 2540}
class Store(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        url = urllib.parse.urlparse(self.path)
        if url.path == "/store.db":
            body, kind = open(sys.argv[3], "rb").read(), "application/octet-stream"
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
http.server.ThreadingHTTPServer((sys.argv[1], int(sys.argv[2])), Store).serve_forever()
PY
STORE_PID=$!
# The payload list as a run of the app kept it (made-up payloads): the
# Library tab shows it as the list from last time, since the real one
# cannot be read from here.
mkdir -p "$DEMO_HOME/.cache/OrbisLink/OrbisLink/payloads"
python3 - "$DEMO_HOME/.cache/OrbisLink/OrbisLink/payloads/catalog.json" <<'PY'
import json, sys
def item(name, version, category, description, date):
    return {"name": name, "filename": name, "url": "https://example.com/payloads/" + name,
            "source": "https://example.com/" + name.split(".")[0], "description": description,
            "last_update": date, "version": version, "category": category}
json.dump({"payloads": [
    item("exemplo-ftp.elf", "v1.2", "Tools", "An FTP server on the console", "2026-10-02"),
    item("exemplo-menu.elf", "v1.1", "Menus", "A menu of shortcuts on the home screen", "2026-11-14"),
    item("exemplo-cheats.elf", "v2.4", "Games", "Cheat menu for games", "2026-09-21"),
    item("shadowmountplus.elf", "v1.0", "Tools", "Mounts game images, and puts homebrew app folders on the home screen",
         "2026-11-30")]}, open(sys.argv[1], "w"))
PY
sleep 2

# The consoles' downloads from this PC leave from its address in the
# namespace (each address there is its own route's source), not the
# console's: hence no restriction to the console's address.
cat > "$CONFIG/orbislink/settings.json" <<JSON
{"console_address":"$PS4_IP","console_name":"Sala PS4","ftp_port":2121,
 "installer_port":12800,"http_bind_address":"$PC_IP","http_port":8765,
 "restrict_to_console_ip":false,"check_already_installed":false,
 "ftp_upload_directory":"/data/pkg/","default_mode":"direct","debug_logging":false,
 "first_run_done":true,
 "games_folder":"$GAMES","convert_output_folder":"$WORK/packages",
 "consoles":[{"name":"Sala PS4","address":"$PS4_IP","type":"ps4"},
             {"name":"Quarto PS5","address":"$PS5_IP","type":"ps5"}],
 "ftp_port_ps5":1337,"save_vault_folder":"$WORK/vault",
 "stream_account_id":"782riWdFIwE="}
JSON

# Sets keys of the app's settings.json (key value …; a value is JSON, or text
# when it is not). Through JSON and not sed: the app rewrites the file with
# other formatting.
setting() {
	python3 -c 'import json, sys
with open(sys.argv[1]) as f:
    settings = json.load(f)
for key, value in zip(sys.argv[2::2], sys.argv[3::2]):
    try:
        settings[key] = json.loads(value)
    except ValueError:
        settings[key] = value
with open(sys.argv[1], "w") as f:
    json.dump(settings, f)' "$CONFIG/orbislink/settings.json" "$@"
}
[ -z "$THEME" ] || setting theme "$THEME"
[ -z "$LANGUAGE" ] || setting language "$LANGUAGE"

# The window's size and the extra states are the driver's doing: the app runs
# on a copy of the interface with the driver inside Main.qml's window.
DRIVER=()
if [ -n "$SIZE$EXTRA" ]; then
	cp -r "${ORBISLINK_QML_DIR:-$REPO/qml/orbislink}" "$WORK/qml"
	cp "$REPO/scripts/screenshots-driver.qml" "$WORK/qml/ShotDriver.qml"
	cp "$REPO/scripts/screenshots-components.qml" "$WORK/qml/ComponentSheet.qml"
	cp "$REPO/scripts/screenshots-patterns.qml" "$WORK/qml/PatternSheet.qml"
	[ "$(tail -n 1 "$WORK/qml/Main.qml")" = "}" ] \
		|| { echo "Main.qml does not end with its window's }." >&2; exit 1; }
	sed -i '$ s/^}$/    ShotDriver {}\n}/' "$WORK/qml/Main.qml"
	export ORBISLINK_QML_DIR="$WORK/qml"
	[ -z "$SIZE" ] || DRIVER=(--shot-size "$SIZE")
fi
# The pictures a scene of the driver's failed in, which are not kept.
FAILED=()
# The pictures taken, whose layout reports are read at the end.
TAKEN=()

shot() {
	local name="$1"; shift
	if [ -n "$ONLY" ] && ! grep -qE -- "$ONLY" <<<"$name"; then
		return 0
	fi
	rm -f "$CONFIG/orbislink/queue.json"
	# The full output is kept: when the screenshot fails, what matters
	# is what the application said, not a bare "failed".
	local output="$WORK/gui-$name.log"
	# An app that never comes to its screenshot is stopped, and tried again; so
	# is one whose picture came before its scene's last step, on a busy machine.
	local scene=""
	[[ " $* " != *" --shot-scene "* ]] || scene=1
	rm -f "$OUT/$name"
	local report=()
	[ -z "$LAYOUT" ] || report=(--layout-report "$OUT/${name%.png}.layout.txt")
	for _ in 1 2 3; do
		DISPLAY="$DISPLAY_NUM" XDG_CONFIG_HOME="$CONFIG" HOME="$DEMO_HOME" QT_QPA_PLATFORM=xcb \
			timeout -k 5 180 "$GUI" --screenshot "$OUT/$name" "${report[@]}" "${DRIVER[@]}" "$@" > "$output" 2>&1 || true
		if [ -s "$OUT/$name" ] && { [ -z "$scene" ] || grep -q "shot scene: .* done\|shot driver: " "$output"; }; then
			break
		fi
		rm -f "$OUT/$name" "$CONFIG/orbislink/queue.json"
	done
	grep -iE "screenshot|warning: n" "$output" || true
	# A scene that failed left a picture of something else.
	if grep -q "shot driver: " "$output"; then
		grep "shot driver: " "$output" >&2
		rm -f "$OUT/$name"
		FAILED+=("$name")
		return 0
	fi
	if [ ! -s "$OUT/$name" ] && [ -n "$scene" ] && grep -q "Screenshot saved" "$output"; then
		echo "shot driver: $name was taken before its scene was done, three times" >&2
		FAILED+=("$name")
		return 0
	fi
	if [ ! -s "$OUT/$name" ]; then
		echo "Screenshot $name failed. What the application said:" >&2
		sed 's/^/    | /' "$output" >&2
		exit 1
	fi
	# Qt writes a pHYs chunk: keep only IHDR, IDAT and IEND, as the logo
	# generator does (keepCritical in branding/logo/generator/render.js).
	python3 - "$OUT/$name" <<'PY'
import struct, sys
with open(sys.argv[1], "rb") as f:
    data = f.read()
parts, at = [data[:8]], 8
while at < len(data):
    size, kind = struct.unpack(">I4s", data[at:at + 8])
    if kind in (b"IHDR", b"IDAT", b"IEND"):
        parts.append(data[at:at + 12 + size])
    at += 12 + size
with open(sys.argv[1], "wb") as f:
    f.write(b"".join(parts))
PY
	TAKEN+=("${name%.png}")
	echo "    $OUT/$name"
}

echo "==> screenshots"
shot 01-queue.png --screenshot-delay 8000 \
	--enqueue "$WORK/jogo.pkg" --enqueue "$WORK/patch.pkg" --enqueue "$WORK/dlc.pkg"
shot 02-drop-overlay.png --screenshot-delay 2500 --demo-overlay
shot 03-ftp-browser.png --screenshot-delay 3500 --demo-tab 1
shot 04-settings.png --screenshot-delay 2500 --demo-settings
shot 19-about.png --screenshot-delay 2500 --demo-settings-section 6
shot 05-file-menu.png --screenshot-delay 4000 --demo-tab 1 --demo-menu
shot 06-remote-play.png --screenshot-delay 3500
shot 20-orbislink-tv.png --screenshot-delay 3500 --demo-sibling-tip card
shot 07-register-console.png --screenshot-delay 3500 --demo-register
shot 12-keyboard-map.png --screenshot-delay 3500 --demo-keys
shot 08-diagnostics.png --screenshot-delay 4000 --demo-log
shot 09-wizard.png --screenshot-delay 3000 --demo-wizard
shot 10-update.png --screenshot-delay 3000 --demo-update
shot 13-games.png --screenshot-delay 3500 --demo-games
shot 15-saves.png --screenshot-delay 6000 --demo-view saves
shot 16-payloads.png --screenshot-delay 5000 --demo-view payloads

# The idle stage follows the theme (background, grid and text): without a light
# screenshot, white text on the white background would go unnoticed.
setting theme light
shot 11-remote-play-light.png --screenshot-delay 3500

# The PS5 in use: its games library, the homebrew store (homebrew.page and
# PKG-Zone together; PKG-Zone is slower to answer, hence the longer wait) and
# the payloads on it (the community's list needs the internet).
setting theme "${THEME:-dark}" console_address "$PS5_IP" console_name "Quarto PS5"
shot 14-library.png --screenshot-delay 8000 --demo-view games
# The store is in order of downloads, which the app asks PKG-Zone for one app
# at a time (minutes, the first time). A downloads.json kept by a run of the
# app (ORBISLINK_STORE_COUNTS=…/hb-stores/api.pkg-zone.com/downloads.json)
# lets the picture show that order at once.
if [ -n "${ORBISLINK_STORE_COUNTS:-}" ] && [ -f "$ORBISLINK_STORE_COUNTS" ]; then
	COUNTS_DIR="$DEMO_HOME/.cache/OrbisLink/OrbisLink/store/hb-stores/api.pkg-zone.com"
	mkdir -p "$COUNTS_DIR"
	cp "$ORBISLINK_STORE_COUNTS" "$COUNTS_DIR/downloads.json"
fi
setting stores "[{\"name\":\"Loja de Exemplo\",\"url\":\"$STORE_URL\",\"kind\":\"hb-store\",\"enabled\":true}]"
shot 17-store.png --screenshot-delay 15000 --demo-view store
setting stores "[]"
shot 18-payloads-ps5.png --screenshot-delay 5000 --demo-view payloads

if [ -n "$EXTRA" ]; then
	. "$REPO/scripts/screenshots-extra.sh"
fi

if [ "${#FAILED[@]}" -gt 0 ]; then
	echo "Not as meant, so not kept: ${FAILED[*]}" >&2
	exit 1
fi
if [ -n "$LAYOUT" ] && [ "${#TAKEN[@]}" -gt 0 ]; then
	echo "==> layout reports"
	python3 "$REPO/scripts/check-layout-reports.py" "$OUT" --only "${TAKEN[@]}"
fi
echo "Screenshots ready in $OUT"
