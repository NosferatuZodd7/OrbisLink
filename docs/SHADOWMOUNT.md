# ShadowMountPlus in OrbisLink

ShadowMountPlus runs on a jailbroken PS5 and puts game folders and images
(`.ffpkg`, `.exfat`, `.ffpfs`, `.ffpfsc`) on the home screen. OrbisLink talks
to its HTTP API. This is interoperation by protocol only: the API was read
from its published documents (`docs/api.md`, `docs/openapi.yaml` and
`config.ini.example` at
https://github.com/drakmor/ShadowMountPlus/tree/9655b9d8c757c2b937ccc36a89f0e391d299dcde,
branch `1.7`), and none of its code is in this repository.

Everything here is **built and covered by automated tests only**. None of it
has been tried on a real PS5 yet.

## Where it appears

| Where | Build flag | What it does |
|---|---|---|
| Settings › Consoles › **Health and safety** | `ORBISLINK_WITH_CONSOLE_ENV` (testing builds) | Reads its `config.ini` for the API's three values, then asks `/api/v1/version` once. Says whether it answers this PC, and warns in red when it does: its API then answers the whole network. |
| **ShadowMountPlus** page in the navigation (PS5 only), marked *Experimental* | `ORBISLINK_WITH_SHADOWMOUNT` (testing builds) | Its games, moving a game to another drive, uninstalling, mounting, uploads to the drives it offers, and its settings (read only). |
| The queue, after an image is sent over FTP | all builds | Asks it to scan, then checks that `/api/v1/images` lists the image. |

Both flags are off by default and in the stable releases.

## What is sent, and to where

- Only the **console in use**, by its **IPv4 address**. A name is never
  resolved. Nothing in a reply is ever used as an address or a link.
- Only its own port: 10101, or the port its `config.ini` sets. Whatever
  the file says, no request goes to a port below 1024, nor to a port
  another console service uses: the payload loaders (9020, 9021, 9025,
  9026, 9090, 50000), the command IPC (9028, 9030), the shell (2323), the
  debugger (2159), the kernel logs (3232, 9081), the FTP servers (1337,
  2121), the web server (8080), RPC (8000) and the package installers
  (9090, 12800). The page then says to give its API a free port.
- Only these routes, each `POST` with a JSON body of at most 4096 bytes,
  each with its own reply cap and time limit:
  `version`, `settings`, `storage`, `games`, `images`, `scan`,
  `games/mount`, `games/unmount`, `games/uninstall`, `games/move`,
  `games/storage/status`, `games/storage/cancel`.
  Deleting, the SMB routes and changing its settings cannot be reached from
  the app at all (`smp::Client::routeAllowed`).
- No credentials, no cookies, and redirects are not followed.
- `scan` always sends `{"reset_attempts": true}`, as the app's other callers do.
- `mount` never asks for `rw`: its own default mode is used.

## What is read, and how

- **Replies are read tolerantly.** Its OpenAPI file is stricter than its
  real answers, so a reply is accepted when it is a JSON object with a
  numeric `status` (and `api_version` on `/version`). Unknown fields are
  ignored. Lists are capped (10 000 games). Text from the console is cut at
  1 KiB and always shown as plain text, never as rich text, so a game name
  such as `<img src=…>` loads nothing.
- **The version string is shown, never compared.** Builds report
  `git describe` text. What is offered depends on `api_version == 1`, its
  `capabilities` list and its own per-game flags (`can_uninstall`,
  `can_manage_source`, `installed_pkg`). A flag missing from a reply counts
  as "no", so 1.7beta1 gets the lists, Scan, Mount and Unmount only. Any
  other `api_version` stops everything after `/version`.
- **SMB shares are never a destination.** A destination is kept only when it
  is not `remote` and its path starts with `/data/`, `/mnt/usb` or
  `/mnt/ext`. A destination's `source` is never kept, shown or logged.
- **Its `config.ini` holds SMB passwords in plain text.** It is read over
  FTP into memory only (at most 64 KiB, with no SIZE first: some console
  servers do not know it), never through a file on this PC. Only `[api] enabled`, `bind_address` and `port` (or
  1.7beta1's flat `api_enabled`, `api_bind_address`, `api_port`) are kept,
  and the buffer is overwritten at once. Nothing of it is logged or put in
  a report. The tests check this with a canary password.
- The log names the route and the HTTP status only, never the address, a
  title or a body.

## Confirmations

Uninstall and Move each open a confirmation (`ConfirmDialog.qml`), and so
does the first Mount of each run of the app, with the corruption warning
below first. Focus starts on **Cancel**, Esc cancels, Enter presses only
the focused button, and focus goes back to the button that opened it. The
C++ side refuses the action without its own `confirmed` flag, and checks
again that the game offers it and that a move's destination is one the API
offered. Uninstall says what goes: an installed package is deleted by the
console; for a folder or an image only the home screen entry goes, and the
files stay where they are (ShadowMountPlus may add them back at its next
scan). The Store's **Remove** is confirmed the same way.

> ShadowMountPlus's authors warn that mounting images can cause shutdown
> problems and data corruption, especially on the internal drive and on
> older firmware. Back up your saves first (Save vault). An external USB
> drive is recommended.

The same warning sits above **Send** on the Upload tab, and in the
confirmation of a move to the internal drive. Sending or moving to the
internal drive needs a ticked box first: *I have a backup and want the
internal drive anyway*.

## Moves, and what happens when something breaks

A move runs on the console as a job. ShadowMountPlus copies the game, then
deletes the original in `finalizing`, which cannot be cancelled. It keeps
only its last job, and has one job slot.

- Before a move is asked for, the app saves a *requested* record
  `{address, port, title, name, from, to}` in its settings, one per console
  (`shadowmount_moves`). Once the job id comes back it is added, with the
  last state seen. The record is cleared only when the job ends, so an app
  restart, a reboot or a switch to another console picks it up again.
- A job is the app's only when its id, its title and its operation (`move`)
  all match the record.
- It is followed by its job id (`{"job_id": N}`) every second. After three
  missed answers it asks every 5 s and says *The console stopped answering
  during the move*; after a minute with no progress it says so too. It never
  retries a move and never cancels one on its own. Switching consoles stops
  only the app's polling; a move request already on its way is not cut
  short, and its job id is saved for that console.
- When the console answers again and the job is gone (404, idle, or
  another job), the message depends on the last state seen:
  - ShadowMountPlus said it failed while copying: *The move of … did not
    finish. The original is still at …. … may hold an incomplete copy:
    remove it on the console before playing.*
  - while deleting the original, or a failure while deleting: *The copy of
    … at … was complete. ShadowMountPlus had started deleting the original
    at …, which may now be incomplete. Play the copy at ….*
  - Lost while preparing or copying: the app reads the game list first.
    Listed at the destination: the move seems to have finished. Listed at
    the source: the original is there, and the destination may hold an
    incomplete copy to check. Not listed, or the list unreadable: *Check
    both … and … on the console before removing anything: one of them holds
    the game.* No advice ever names the only good copy for removal.
- A move request whose reply is lost, or comes back without a job id, has
  an unknown outcome. The *requested* record stays; the app asks `{}` and
  follows a job for that title if there is one. Otherwise it says it does
  not know whether the move started, and asks to check both places before
  trying again.
- When the page opens it asks `{}` once. A job started elsewhere is shown
  (*started elsewhere*), and Move and Uninstall stay off until it ends.

## Uploads

Uploads go through the app's transfer queue over FTP, like any other upload.

- **No read-back.** Each file's size is checked once it is sent. Its
  content is not read back: there is no hash on the console side to compare
  with, and reading it all back would double the time.
- An image is sent as
  `<drive>/orbislink/staging/<installation>/<task>/<name>.orbislink-part`
  (`<installation>`: 8 random characters this copy of the app keeps, so two
  apps at work on one console never touch each other's files), outside the
  folders ShadowMountPlus scans (`<drive>` is `/data`, `/user/data`,
  `/mnt/usbN` or `/mnt/extN`). Only once its size is right is it renamed to
  its final name. A final name that is taken is never written over, and the
  conflict dialog offers no *Replace* for it: it may be mounted. When the
  server has no `SIZE`, the name is checked by listing its folder; a
  listing that fails counts as taken.
- **Try again goes on** from the bytes its own staging file holds (its size, no
  read-back). An error keeps the staging file for that; a cancel deletes it
  and its task folder.
- A game folder (one with `eboot.bin` or `sce_sys/param.*`) goes up into
  `<drive>/orbislink/staging/<installation>/<random>/<folder>` and is renamed into place
  whole, once all of its files are there and their count and total size on
  the console match what was sent. `eboot.bin` and `sce_sys/param.*` are
  sent last, and not at all when another file of the folder failed. A
  folder of that name already in place is never written over: nothing is
  sent, and the queue says to delete or rename it first.
- Firmware library overrides (`fakelib/`, `backports/`) are never sent.
- Before sending, the page refuses a file of 4 GiB or more for a FAT32
  drive (`msdosfs`), and a name over 255 bytes (an image's with the
  `.orbislink-part` suffix).
- Afterwards the app asks ShadowMountPlus to scan, then checks that
  `/api/v1/images` lists the image, and says so in the queue.

## Security notes

- ShadowMountPlus's API has no password. It sends
  `Access-Control-Allow-Origin: *` and allows Private Network Access, so a
  web page opened on any device on the same network can drive it. When its
  API answers this PC, the page and the Health and safety block say so in
  red. The app never changes its LAN setting: its settings are read only.
- Starting it again is a button (*Start ShadowMountPlus again*), never
  automatic. It sends the console's own copy of its file to the ELF loader,
  so it runs only on a click. When the console has no copy, the button
  becomes *Download and start*, and the text above it names where the file
  would come from (the app's payload list) before anything is downloaded.
  Only an entry pinned with a SHA-256 is downloaded, and the file is checked
  against it before it is sent.
- Every state of the page says what to do next: its API off, or bound to
  the console only (with the exact line to change in `config.ini`, for 1.7
  and for 1.7beta1), its port refused, not found, or not answering.
- Requests to `/api/v1/images` after an upload are made only when
  ShadowMountPlus was found on that console.
- Looking for it opens no new connections to other services. The console
  environment check reads `config.ini` over the FTP connection already in
  use, then asks only ShadowMountPlus's own port (above). What else runs
  is known from the status check and the activators' settings files.

## Tests

- `tests/test_shadowmount.cpp` runs against made-up answers of 1.7 and
  1.7beta1 (`tests/fixtures/shadowmount`). It covers: gating, SMB
  filtering, refused routes and ports (no connection made), the config read
  in memory, size caps, uploads that fit their drive, the probe states
  (through a real FTP client, with and without `SIZE`), mount, unmount and
  cancel on both versions, and a move followed through a lost reply, a
  reboot, a failure while deleting and another job.
- `tests/test_upload_staging.cpp` sends images and game folders through the
  queue against an FTP server in memory: staging and rename, nothing
  written over (also without `SIZE`), Try again going on from its staging file,
  a cancel in the middle of a file, and `eboot.bin`/`param` held back after
  a failure.
- `gui_shadowmount_en` and `gui_shadowmount_pt` click the page through
  against a made-up PS5 on 127.0.0.1. A game name, a version and a drive
  holding an `<img>` must make 0 requests, the shared header, combo box and
  menu must show markup as text, Esc must send nothing and give focus back,
  the first mount must be asked, a move to the internal drive must need the
  backup box, a move must be followed across a console switch, and Confirm
  must send one uninstall.
- `integration_mock_console` sends an image through the queue's staging and
  rename.
- `no_private_data` checks `docs/`, the README, the fixtures, these tests
  and the firmware table for real addresses, e-mail addresses, MAC addresses, user folders and the
  canary password.
