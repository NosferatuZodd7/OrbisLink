# SPDX-License-Identifier: AGPL-3.0-or-later
#
# The states the README's pictures leave out, for a design review. Sourced by
# screenshots.sh with ORBISLINK_SHOTS_EXTRA=1, after its own pictures: its
# variables, its fake consoles, setting() and shot() are in reach. The scenes
# named with --shot-scene are in screenshots-driver.qml.
#
# Example data only, as in the README's pictures: the two consoles, the
# account PlayerOne (and a PlayerTwo beside it), games "… de Exemplo".

# An address nothing answers on, for a console that is off.
OFF_IP=192.0.2.99
[ "$PS4_IP" != 127.0.0.1 ] || OFF_IP=127.0.0.99
CONSOLES="[{\"name\":\"Sala PS4\",\"address\":\"$PS4_IP\",\"type\":\"ps4\"},
 {\"name\":\"Quarto PS5\",\"address\":\"$PS5_IP\",\"type\":\"ps5\"}]"
use_ps4() { setting console_address "$PS4_IP" console_name "Sala PS4" "$@"; }
use_ps5() { setting console_address "$PS5_IP" console_name "Quarto PS5" "$@"; }

echo "==> extra states: more on the fake consoles"
# A game installed on the PS4 (the library's "Installed on the console", with
# its details and cheats), and a file to send that is already there.
mkdir -p "$CONSOLE/user/app/CUSA00002"
pkg "$CONSOLE/user/app/CUSA00002/app.pkg" "Aventura de Exemplo" \
	"EP0000-CUSA00002_00-AVENTURAEXEMPLO0" gd 01.00 "" 2000000
# A decrypted save in the vault, as a save tool exports one (made-up bytes).
python3 - "$REPO/tools/mock-console" "$WORK/vault/Decrypted/Aventura de Exemplo" <<'PY'
import base64, os, sys
sys.path.insert(0, sys.argv[1])
from make_test_pkg import build_sfo
save = sys.argv[2]
os.makedirs(os.path.join(save, "sce_sys"))
with open(os.path.join(save, "sce_sys", "param.sfo"), "wb") as f:
    f.write(build_sfo({"TITLE_ID": "CUSA00002", "MAINTITLE": "Aventura de Exemplo",
                       "SUBTITLE": "Capítulo 2", "DETAIL": "Exemplo",
                       "SAVEDATA_DIRECTORY": "SAVE0001",
                       "ACCOUNT_ID": base64.b64decode("782riWdFIwE=")}))
with open(os.path.join(save, "sce_sys", "keystone"), "wb") as f:
    f.write(os.urandom(96))
with open(os.path.join(save, "save.dat"), "wb") as f:
    f.write(os.urandom(50000))
PY
# An archive that asks for its password, when 7-Zip is here to make it.
SEVENZIP="$(command -v 7z || command -v 7zz || true)"
if [ -n "$SEVENZIP" ]; then
	(cd "$WORK" && "$SEVENZIP" a -pexemplo -mhe=on "$DEMO_HOME/Downloads/Jogo-de-Exemplo.7z" jogo.pkg >/dev/null)
fi
# The consoles again, with what the testing builds' pages talk to: a kernel
# log on both, and on the PS5 a NOVA Bridge and ShadowMountPlus. Uploads go
# slowly, to be seen under way.
ps4_mock() { # <ftp port>
	kill "$MOCK_PID" 2>/dev/null || true
	wait "$MOCK_PID" 2>/dev/null || true
	python3 "$REPO/tools/mock-console/mock_console.py" --host "$PS4_IP" --ftp-port "$1" --api-port 12800 \
		--discovery-port 987 --discovery-name "Sala PS4" --root "$CONSOLE" --slow 0.5 --ftp-slow 0.3 \
		--klog-port 3232 > "$WORK/mock.log" 2>&1 &
	MOCK_PID=$!
}
ps4_mock 2121
kill "$MOCK5_PID" 2>/dev/null || true
wait "$MOCK5_PID" 2>/dev/null || true
python3 "$REPO/tools/mock-console/mock_console.py" --host "$PS5_IP" --ftp-port 1337 \
	--api-port 12800 --dpi-v2 --discovery-port 9302 --discovery-ps5 --discovery-name "Quarto PS5" \
	--root "$CONSOLE5" --nova-port 7710 --shadowmount-port 10101 --klog-port 9081 > "$WORK/mock5.log" 2>&1 &
MOCK5_PID=$!
sleep 2

echo "==> extra states: screenshots"
# ── No console yet, and the very first start.
setting consoles '[]' console_address "" console_name ""
shot 30-no-consoles.png --screenshot-delay 3500
shot 31-no-consoles-games.png --screenshot-delay 3500 --demo-view games
setting first_run_done false
shot 32-first-run.png --screenshot-delay 3500
setting first_run_done true consoles "$CONSOLES"
use_ps4
shot 33-wizard-on-the-console.png --screenshot-delay 3500 --demo-wizard --shot-scene wizard-2
shot 34-wizard-remote-play.png --screenshot-delay 3500 --demo-wizard --shot-scene wizard-3

# ── A console that does not answer, and one whose FTP refuses.
setting consoles "[{\"name\":\"Sala PS4\",\"address\":\"$PS4_IP\",\"type\":\"ps4\"},
 {\"name\":\"Quarto PS5\",\"address\":\"$OFF_IP\",\"type\":\"ps5\"}]" \
	console_address "$OFF_IP" console_name "Quarto PS5"
shot 35-console-off.png --screenshot-delay 6000
shot 36-console-off-games.png --screenshot-delay 6000 --demo-view games
shot 37-console-off-saves.png --screenshot-delay 6000 --demo-view saves
shot 38-console-off-payloads.png --screenshot-delay 6000 --demo-view payloads
shot 39-console-off-queue.png --screenshot-delay 9000 --enqueue "$WORK/jogo.pkg" --shot-scene queue
setting consoles "$CONSOLES"
use_ps4
# The console goes away in the middle of an install: the job goes back to
# waiting and the app says what to open (it does not mark the job as failed).
(sleep 6; kill "$MOCK_PID" 2>/dev/null) &
GONE_PID=$!
shot 62-installer-gone.png --screenshot-delay 40000 --shot-scene queue --enqueue "$WORK/jogo.pkg"
wait "$GONE_PID" 2>/dev/null || true
# The PS4 with its FTP on a port the app does not try (it tries 2121, 1337, 21).
ps4_mock 2999
sleep 2
shot 40-ftp-refused.png --screenshot-delay 6000 --demo-tab 1
shot 41-ftp-refused-help.png --screenshot-delay 6000 --shot-scene open-files
ps4_mock 2121
sleep 2

# ── The consoles' page: its dialogs and menus.
shot 42-add-console.png --screenshot-delay 5000 --shot-scene add-console
shot 43-console-menu.png --screenshot-delay 4500 --shot-scene console-menu
setting accounts '[{"label":"PlayerOne","account_id":"782riWdFIwE="},
 {"label":"PlayerTwo","account_id":"EDJUdpi63P4="}]'
shot 44-account-menu.png --screenshot-delay 4500 --shot-scene account-menu
setting stream_account_id ""
shot 45-account-picker.png --screenshot-delay 4500 --shot-scene connect
setting stream_account_id "782riWdFIwE="
shot 46-login-pin.png --screenshot-delay 4500 --shot-scene login-pin
shot 54-remote-play-launch.png --screenshot-delay 4500 --shot-scene launch
shot 47-send-to-tv.png --screenshot-delay 4500 --shot-scene send-to-tv
shot 48-orbislink-tv-details.png --screenshot-delay 4000 --demo-sibling-tip details

# ── Remote Play with no console (--demo-stream): the stage's bars, a page
# over it, the question before rest mode.
shot 50-session.png --screenshot-delay 6000 --demo-stream --shot-scene connect
shot 51-session-rest-mode.png --screenshot-delay 7000 --demo-stream --shot-scene rest-mode
shot 52-page-over-the-picture.png --screenshot-delay 5000 --demo-section games
shot 53-keyboard-map-end.png --screenshot-delay 3500 --demo-keys --shot-scene keys-end

# ── The transfers: under way, done, failed, asking.
shot 55-queue-under-way.png --screenshot-delay 7000 --shot-scene queue \
	--enqueue "$WORK/jogo.pkg" --enqueue "$WORK/patch.pkg" --enqueue "$WORK/dlc.pkg"
shot 56-upload-under-way.png --screenshot-delay 7000 --shot-scene queue \
	--enqueue-ftp "$WORK/jogo.pkg" --ftp-folder /data/pkg/
shot 57-upload-conflict.png --screenshot-delay 5000 \
	--enqueue-ftp "$DEMO_HOME/Downloads/App-de-Exemplo.pkg" --ftp-folder /data/pkg/
shot 58-disc-dropped.png --screenshot-delay 5000 --demo-games --shot-scene drop-disc
shot 59-delete-file.png --screenshot-delay 5000 --demo-tab 1 --shot-scene delete-file
shot 60-folder-made.png --screenshot-delay 5000 --demo-tab 1 --shot-scene make-folder
shot 60-move-to.png --screenshot-delay 6000 --demo-tab 1 --shot-scene move-to
use_ps5
shot 61-queue-done.png --screenshot-delay 9000 --shot-scene queue --enqueue "$WORK/dlc.pkg"
use_ps4

# ── The games: a disc's and a game's details, cheats, a place's tools.
shot 63-disc-details.png --screenshot-delay 5000 --demo-games --shot-scene game-details
shot 108-disc-settings.png --screenshot-delay 5000 --demo-games --shot-scene game-settings
shot 109-disc-settings-ps1.png --screenshot-delay 5000 --demo-games --shot-scene game-settings-ps1
shot 110-disc-settings-lines.png --screenshot-delay 5000 --demo-games --shot-scene game-settings-lines
shot 64-captures.png --screenshot-delay 8000 --demo-view games --shot-scene captures
shot 65-game-details.png --screenshot-delay 10000 --demo-view games --shot-scene installed-details
shot 66-cheats.png --screenshot-delay 12000 --demo-view games --shot-scene cheats
shot 67-archive-password.png --screenshot-delay 10000 --demo-view games --shot-scene archive-password
shot 68-organise.png --screenshot-delay 10000 --demo-view games --shot-scene organise
shot 69-places.png --screenshot-delay 6500 --demo-view games --shot-scene places
use_ps5
shot 70-library-place.png --screenshot-delay 8000 --demo-view games --shot-scene library-place
shot 71-library-details.png --screenshot-delay 10000 --demo-view games --shot-scene library-details
use_ps4

# ── The other pages.
shot 72-store-ps4.png --screenshot-delay 12000 --demo-view store
shot 73-store-local.png --screenshot-delay 8000 --demo-view store-local
shot 75-trophies.png --screenshot-delay 7000 --demo-view trophies
shot 76-saves-decrypted.png --screenshot-delay 6000 --demo-view saves --shot-scene saves-decrypted
shot 77-save-details.png --screenshot-delay 8000 --demo-view saves --shot-scene save-details
shot 78-prepare-save.png --screenshot-delay 9000 --demo-view saves --shot-scene prepare-save
shot 106-saves-picked.png --screenshot-delay 7000 --demo-view saves --shot-scene saves-picked
shot 107-saves-accounts.png --screenshot-delay 7000 --demo-view saves --shot-scene saves-accounts
use_ps5
shot 79-saves-ps5.png --screenshot-delay 7000 --demo-view saves
shot 80-trophies-ps5.png --screenshot-delay 7000 --demo-view trophies
# The payloads' Library tab, which only a PS5's page has.
shot 74-payloads-library.png --screenshot-delay 6000 --demo-view payloads-library
shot 100-store-stores.png --screenshot-delay 6000 --demo-view store --shot-scene store-stores
shot 111-store-shared-id.png --screenshot-delay 6000 --demo-view store --shot-scene store-shared-id
setting stores "[{\"name\":\"Loja de Exemplo\",\"url\":\"$STORE_URL\",\"kind\":\"hb-store\",\"enabled\":true}]"
shot 105-store-details.png --screenshot-delay 15000 --demo-view store --shot-scene store-details
setting stores "[]"
shot 101-payloads-send.png --screenshot-delay 6000 --demo-view payloads --shot-scene payloads-send
shot 102-payloads-order.png --screenshot-delay 7000 --demo-view payloads --shot-scene payloads-order
shot 103-payloads-menu.png --screenshot-delay 6000 --demo-view payloads --shot-scene payloads-menu
shot 104-payloads-delete.png --screenshot-delay 6000 --demo-view payloads --shot-scene payloads-delete
shot 81-shadowmount.png --screenshot-delay 6000 --demo-view shadowmount
shot 82-shadowmount-upload.png --screenshot-delay 6000 --demo-view shadowmount --shot-scene shadowmount-1
shot 83-shadowmount-settings.png --screenshot-delay 6000 --demo-view shadowmount --shot-scene shadowmount-2

# ── The settings, page by page (the README has Consoles and About), their
# ends, and what the testing builds add to the console's status.
shot 84-settings-consoles-end.png --screenshot-delay 5000 --demo-settings-section 0 --shot-scene settings-end
shot 85-nova-pair.png --screenshot-delay 6000 --demo-settings-section 0 --shot-scene nova-pair
shot 86-nova-connect.png --screenshot-delay 6000 --demo-settings-section 0 --shot-scene nova-connect
use_ps4
shot 87-settings-accounts.png --screenshot-delay 3000 --demo-settings-section 1
shot 88-settings-console.png --screenshot-delay 3000 --demo-settings-section 2
shot 89-settings-console-end.png --screenshot-delay 3500 --demo-settings-section 2 --shot-scene settings-end
shot 90-settings-remote-play.png --screenshot-delay 3000 --demo-settings-section 3
shot 91-settings-remote-play-end.png --screenshot-delay 3500 --demo-settings-section 3 --shot-scene settings-end
shot 92-settings-personalisation.png --screenshot-delay 3000 --demo-settings-section 4
shot 93-settings-personalisation-end.png --screenshot-delay 3500 --demo-settings-section 4 --shot-scene settings-end
shot 94-settings-colour.png --screenshot-delay 4000 --demo-settings-section 4 --shot-scene colour
shot 95-settings-general.png --screenshot-delay 3000 --demo-settings-section 5
shot 96-settings-general-end.png --screenshot-delay 3500 --demo-settings-section 5 --shot-scene settings-end
shot 97-about-end.png --screenshot-delay 3500 --demo-settings-section 6 --shot-scene settings-end
shot 98-console-log.png --screenshot-delay 5000 --demo-log --shot-scene klog
# The shared components, one of each, in this theme (scripts/screenshots-components.qml).
shot 99-components.png --screenshot-delay 3000 --shot-scene components
shot 99-patterns.png --screenshot-delay 4000 --shot-scene patterns
shot 99-states.png --screenshot-delay 4500 --shot-scene states
