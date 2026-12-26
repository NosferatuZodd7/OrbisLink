# Re-signing saves

"Re-signing" means giving a save to another PSN account (and, on a PS4, to
another console user) so that a game run by that account accepts it. A save
names its owner inside its encrypted image, in the image's own `param.sfo`,
so a real re-sign changes encrypted contents.

OrbisLink offers three paths, and is plain about a fourth that cannot exist:

| | Path | Where the work happens | Result usable by a game? |
|---|---|---|---|
| 1 | Offline metadata re-sign of a **decrypted** save | this PC | No, not until a console encrypts it |
| 2 | Re-sign with a jailbroken PS5 (optional) | the PS5, through GarlicTransfer's helper | Yes (to be confirmed on hardware) |
| 3 | "Prepare for use…" of a **decrypted** save (1, then encrypted by a jailbroken PS5) | this PC, then the PS5, through GarlicTransfer's helper | Yes (to be confirmed on hardware) |
| 4 | Re-sign of an **encrypted** save on the PC | — | Impossible without console keys; not done |

## 1. Offline metadata re-sign of a decrypted save

**Input**: a decrypted save folder, as Apollo Save Tool, HTOS or GarlicTransfer
export one: the game's own files plus `sce_sys/param.sfo` (always),
`sce_sys/keystone` and `sce_sys/icon0.png` (usually), and sometimes a
`chives.json` for a PS5 export.

**What it does** (`resignDecryptedSaveCopy`, `src/orbislink/saves/save_decrypted.cpp`):

1. Checks the request first: the new Account ID must be 16 hex digits in
   `param.sfo`'s byte order, and not all zeros. Nothing is copied for a
   request that cannot work.
2. Works out the new `param.sfo` in memory:
   - `ACCOUNT_ID` set to the new account, in the format the file already has
     (`0x0404` on PS4, `0x0004` on PS5);
   - optionally, Apollo's three `PARAMS` patches (PS4 layout): the console
     user id at `+0x04`, the console tie at `+0x08` (HMAC-SHA256 of the
     target console's OpenPSID with the public key), and `title_id_1`
     copied over `title_id_2`.
3. Copies the whole folder to a hidden working folder beside the
   destination (links refused, sizes capped), checks the copied
   `param.sfo` is still the one the patch was made from, writes the new one.
4. Reads it back: same size, the new owner there, and **no byte changed
   outside the ranges asked for**. Any difference throws the copy away.
5. Renames the working folder into place. The original is never written.

**Result**: `OfflineResignResult` with `ok`, the new folder, which fields
changed (`ACCOUNT_ID`, `PARAMS.user_id`, `PARAMS.psid_hmac`,
`PARAMS.title_id_2`), the account before and after, `fullResign = false`
and `needsConsoleEncryption = true`, and always the message:

> Metadata re-signed on a decrypted save; it still has to be encrypted by a
> console to be used.

To be used by a game the folder then goes through a console tool that
imports decrypted saves (Apollo Save Tool on a jailbroken PS4, a PS5 save
helper, HTOS's console agent); "Prepare for use…" (section 3) does that with
a jailbroken PS5.

Notes:

- The code does not check the platform before applying the `PARAMS`
  patches; it applies them whenever `PARAMS` is longer than `0x50` bytes, as
  Apollo does. They are documented, and meant, for PS4 saves.
- This is pure file work and is fully unit-tested
  ([TESTING.md](TESTING.md)); whether a console accepts the result after
  encrypting it has not been tried.

## 2. Re-sign with a jailbroken PS5 (optional)

The only path that produces a save a game can load, and it is optional:
OrbisLink does not ship the helper, and nothing happens unless the user asks
and agrees to download it.

**What it uses**: GarlicTransfer's local save helper,
`garlic-local-worker.elf`, by earthonion, GPL-3.0 — a payload for a
jailbroken PS5 that decrypts, encrypts and re-signs saves with the console's
own save services. Its `UPSTREAM.md` says it is garlic-worker v1.6.6 with a
local entry point: a direct save listener on port 9023 instead of the public
worker loops.

| | |
|---|---|
| Source | https://github.com/earthonion/GarlicTransfer |
| Pinned commit | `44126f8eb4167804335894c8558e6e6302daed0f` |
| File | `poc/local_worker/garlic-local-worker.elf`, 230 672 bytes |
| SHA-256 | `16afabc222e24362ec47b95560c6b39c2bd242285cb6a662ecd57c91a5e6efac` |
| Kept at | the app's local data folder, `helpers/garlic-local-worker.elf`; its path saved in the settings (`save_helper_file`) |
| ELF loader on the PS5 | TCP 9021 |
| Helper's port | TCP 9023 |
| Protocol | `garlic-local-v1` |

Code: `src/orbislink/saves/garlic_helper.{h,cpp}`,
`SaveVault::resignCopy` (`save_vault.cpp`), the controller's re-sign job
(`src/orbislink/qt/saves_controller.cpp`).

**Steps**

1. **The helper on this PC.** Downloaded from the pinned raw URL through a
   temporary file and kept only when its size and SHA-256 are exactly those
   above (`downloadHelper`, `helperFileValid`). A kept file is checked again
   before every use.
2. **The helper on the PS5.** `startHelper` first asks port 9023 for a
   greeting. If nothing greets, the checked ELF is sent to the PS5's ELF
   loader on 9021 (`PayloadSender`) and the greeting is awaited (up to 30 s
   from the controller). Only PS5 consoles are offered. When the PS5's
   firmware is known and newer than those the file itself lists (up to 14.22,
   `payloads/payload_firmware`), the ELF is not sent and the message says why.
3. **One job.** Each message is a 4-byte big-endian length followed by that
   much JSON (at most 64 KiB):
   - helper → `hello` (`protocol` must be `garlic-local-v1`; `platform`,
     `instance_id`, `capabilities`);
   - client → `job` (`id`: a fresh lower-case UUID, `operation`: `resign`,
     `params.account_id`: the new account, 16 lower-case hex digits in
     `param.sfo` order);
   - helper → `log` and `status` (`running`, `failed` with `error`, `done`);
   - helper → `file_request`; client → `file_data` with the size, then a
     stored ZIP holding `<dir>` (the image) and `<dir>.bin` (the key);
   - helper → `result_start` with a size (at most 2 GiB), then the result
     ZIP; client → `result_ok`;
   - helper → `status: done`.

   A message for another job id, a second file request, a result out of turn
   or of an impossible size, or a message that is not JSON stops the job.
   Cancelling closes the connection at once; the helper cleans up its own
   folder.
4. **What comes back.** The result must be a stored ZIP with exactly the two
   names sent and a non-empty image (`StoredZipReader` checks every header,
   CRC and offset). A changed size or a different key file is logged, not
   refused.
5. **Into the vault.** `SaveVault::resignCopy` keeps the result as a **new
   save** under the new owner's PSID
   (`PS4/SAVEDATA/<new PSID>/<TITLE_ID>/<dir>` and `.bin`), with a copy of
   the listing data whose `param.sfo` files carry the new `ACCOUNT_ID`
   (`patchSfoBytes`, in place) and `resigned_from` in its `info.json`. The
   source backup is only read. If that account already had this save in the
   vault, the one kept becomes an earlier backup. A failure removes
   everything the attempt wrote.
6. The new save is then sent to a console like any other.

**Limits**

- PS4 games' saves only. A PS5 game's save is refused by `resignCopy`.
- Re-signing to the account the save already belongs to is refused.
- A save name ending in `.bin` is refused (the helper would read it as a key).
- Tested against a fake helper only (`test_garlic_helper`,
  `test_save_vault`); **not yet run against the real helper on a real PS5.**

**In the interface** (general terms; the page is being built separately):
*Save vault → a save's details → Re-sign with a jailbroken PS5 (optional)*,
which names the helper, its licence, source, commit and SHA-256 before
anything is downloaded, shows the helper's log while it works, and can be
cancelled.

## 3. Prepare for use: a decrypted save encrypted by a jailbroken PS5

A decrypted save (the Decrypted area of the Save vault) made into a save a
game loads, for an account chosen, kept in the vault, and optionally sent to
a console. The PC never encrypts anything: the PS5 does, with the same
helper as section 2 (its `encrypt` operation), and every result names it.

Code: `garlic::encryptDecryptedSave`, `garlic::folderZipInputs`,
`garlic::saveBlocksFor` (`garlic_helper.{h,cpp}`),
`SaveVault::importEncrypted` (`save_vault.cpp`),
`SavesController::prepareDecrypted` (`saves_controller.cpp`),
`qml/orbislink/PrepareSaveDialog.qml`.

**Before anything starts**: an Account ID (the app's or typed), a PS5 of the
app's list (only PS5 consoles are offered; with none, the dialog says why
instead of failing midway), the one-time agreement to download the helper,
and optionally a console to send it to (a PS4 game's save to a PS4 or a
PS5, a PS5 game's save to a PS5), with the warnings of *Send to*.

**Steps** (on the vault's worker thread; the dialog shows only the four
names below, the details go to the app's log, Ctrl+L):

1. **Preparing…** `inspectDecryptedSave` reads the folder; its `param.sfo`
   must name the save's folder (`SAVEDATA_DIRECTORY`, which becomes the
   helper's `savename` and the vault's `<dir>`) and the game (`TITLE_ID`).
   `resignDecryptedSaveCopy` makes a copy in the vault's
   `.cache/prepare/<time>/save` with `ACCOUNT_ID` set to the account
   (section 1); the original folder is only read. The size asked for is
   `SAVEDATA_BLOCKS` from that `param.sfo` when present (the helper reads it
   the same way, `worker.c:1082-1087`), else `saveBlocksFor(total bytes)`:
   64 KiB blocks (the helper makes `saveblocks * 65536` bytes,
   `worker.c:1090-1091`), every file counted plus 1 MiB, never under the
   helper's own 32 MiB floor (`worker.c:1092-1106`, which only counts the
   files at the top of the folder).
2. **Encrypting…** The helper is downloaded if needed and started on the PS5
   as in section 2. One `encrypt` job: `params` = `savename`, `saveblocks`
   and `account_id` (required by the local listener for every operation but
   `decrypt`, `local_loop.inc`). The archive is the whole copy, every file at
   any depth under its relative name with `/` (`sce_sys/param.sfo` at the
   root, so the helper's `flatten_single_save_directory`, `worker.c:250-334`,
   leaves it as it is), stored, no folder entries, names within the helper's
   `local_validate_zip` rules (`local_validation.c`: no `..`, no backslash,
   no drive letter, under 1024 bytes with its job folder). Links and special
   files are refused before anything is sent. The helper decides PS4 or PS5
   from the save's own `param.sfo` (`detect_upload_is_ps4`,
   `worker.c:906-917`), makes a fresh image, copies the files in, writes the
   account into its `param.sfo`, and sends back `<savename>` and, for a PS4
   save, `<savename>.bin` (`worker.c:1421-1450`). That result is checked:
   exactly those names; a PS4 image starts with `0x01` and its key is a
   96-byte `pfsSKKey`; a PS5 image starts with `0x02` and carries its key at
   `0x800`; `SavePlatformDetector` must confirm the same platform. Anything
   else is refused and nothing is kept.
3. **Keeping it in the vault…** `SaveVault::importEncrypted` copies it in as
   the latest backup of that save of the account's PSID
   (`PS4/SAVEDATA/<PSID>/<TITLE_ID>/<dir>` and `.bin`, or
   `PS5/SAVEDATA/<PSID>/<TITLE_ID>/<dir>`), with the decrypted copy's
   `sce_sys/param.sfo` and `icon0.png` as its listing data (`.meta/<dir>/`,
   PS4 games' saves) and its icon. A backup already there becomes an earlier
   one (the usual rotation, never overwritten). `info.json` gets
   `"encrypted_by": "<console name> (<address>)"` and
   `"made_from": "decrypted"`; *Details* shows "Encrypted by".
4. **Sending…** (when asked) exactly what *Send to* does (`sendSaves`): to the
   user with the save's PSID there, checked to have arrived whole, added to
   the console's list of saves when it does not list it; a PS5 game's save
   only over the same save already there.

The work folder is removed at the end, whatever happened. The final notice
says the save is ready, and under it, quietly, "Encrypted by the PS5
<name> (<address>)".

**Limits**

- Tested against a fake helper (`test_garlic_helper`), a folder console
  (`test_save_vault`) and in the app with a stand-in helper; **not yet run
  against the real helper on a real PS5.** Whether a console and a game
  accept the result, the block count for saves without `SAVEDATA_BLOCKS`,
  and PS5 game saves (with or without `chives.json`) are unconfirmed.
- A `param.sfo` without `SAVEDATA_DIRECTORY` or `TITLE_ID` is refused: the
  console would not know where the save goes.
- Empty sub-folders of the decrypted save are not carried (a ZIP of files
  only).

## What is impossible offline, and why

A save's contents are encrypted with the PFS volume key. That key is stored
only wrapped, in the 96-byte sealed key (`pfsSKKey`: magic, keyset version,
IV, encrypted key, SHA-256 — see
[PS4_SAVE_FORMATS.md](PS4_SAVE_FORMATS.md#the-sealed-key-dirbin)). Unwrapping
it needs keys inside the console's security processor (SAMU on PS4), the
per-keyset `savedatamasterkey` and `savedatamasterhashkey`, which have never
been publicly released.

What the projects that work with saves do, read in their source:

| Project | How it gets the key unwrapped |
|---|---|
| PSFSKKey (cfwprpht, `Program.cs`) | Implements the unwrapping, but reads `savedatamasterkey<N>.bin` and `savedatamasterhashkey<N>.bin` from files the user must supply. No keys ship with it. |
| Apollo Save Tool (bucanero, `source/sd.c`) | On a jailbroken PS4: `decryptSealedKey` opens `/dev/sbl_srv` and calls ioctl `0xc0845302`, then mounts with `sceFsMountSaveData`. |
| garlic-worker (earthonion, `src/ps5/savedata.c`) | On a jailbroken PS5 (or PS4): ioctl `0xc0845302` on `/dev/pfsmgr` with kernel credentials raised; the PS5 `param.sfo` read from the encrypted `PS5PARAM` blob at `0xC00` through `/dev/pfsctl`. |
| HTOS and HTOS-web | Relay every operation to a jailbroken console running garlic-worker. |
| GarlicTransfer / XenoSaves | Fetch encrypted images over the console's Data Transfer and decrypt them on a server or with the local PS5 helper. |
| PSVIETHOA FPKG Builder | Relays to a daemon on the PS5 (garlic-savemgr). |

Every working tool does the cryptography **on a console**. OrbisLink does the
same: it does not decrypt or re-encrypt saves on the PC, and never uses leaked
or undocumented keys. An "offline re-sign" of an encrypted save is therefore
not offered, and the status page lists it as decided not to do, with this
reason.
