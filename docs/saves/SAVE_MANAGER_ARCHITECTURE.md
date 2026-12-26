# Save manager — how it is put together

What the save vault is made of in the code, what each part does and what it
leaves to others. Written against the code, not against plans: when a file
changes, this changes too. The interface is described only in general terms;
[`../app-guide.md`](../app-guide.md#save-vault) has the page itself.

Related pages:

- [PS4_SAVE_FORMATS.md](PS4_SAVE_FORMATS.md) — what a PS4 game's save is, on the console and in the vault
- [PS5_SAVE_FORMATS.md](PS5_SAVE_FORMATS.md) — the same for a PS5 game's save
- [RESIGNING_PIPELINE.md](RESIGNING_PIPELINE.md) — the ways a save can be given to another account, and the one that cannot exist
- [OFFLINE_CAPABILITIES.md](OFFLINE_CAPABILITIES.md) — what works with only this PC, and what needs a console
- [TESTING.md](TESTING.md) — the tests, what they prove and what still needs a console

## The rule everything follows

**OrbisLink never decrypts or encrypts a save on the PC.** A save's contents
are sealed with keys that only the console's security processor holds (see
[RESIGNING_PIPELINE.md](RESIGNING_PIPELINE.md#what-is-impossible-offline-and-why)).
OrbisLink does not carry those keys, does not look for them and uses no
leaked or undocumented key. What it does on the PC is read what is written
in the clear (file layouts, headers, `param.sfo` files outside the image),
copy files whole, and rewrite metadata. Anything that has to touch the
encrypted contents is done by a console.

## Layers

```
 QML page (SavesView.qml)                      the interface, built separately
        │
 SavesController (src/orbislink/qt/saves_controller.*)
        │   threads, progress, the console in use, settings, notices
        │   save_database.* (Qt Sql): the console's list of saves (savedata.db)
        │
 orbislink_core — src/orbislink/saves/ and src/orbislink/pkg/sfo_parser.*
        │   no Qt, no OpenSSL: plain C++17, libcurl and threads only
        │
 the console's FTP server (GoldHEN, etaHEN …)   through the SaveRemote interface
 GarlicTransfer's save helper on a PS5           only when the user asks for it
```

The core does not know about Qt. Texts the user reads are marked with
`QT_TRANSLATE_NOOP("Messages", …)` (`src/orbislink/common/tr.h`), and the
interface translates them when it shows them.

## The parts

| File | What it does | Talks to a console? |
|---|---|---|
| `src/orbislink/saves/save_vault.{h,cpp}` | The vault: scanning a console's saves (PS4 games' in `savedata`, PS5 games' in `savedata_prospero`), the USB drives' (`PS4/SAVEDATA`), and the vault folder; backing up, putting back, the earlier backups kept, deleting from the vault, and making a re-signed copy in the vault from what a re-signer gives back. | Yes, through `SaveRemote` (FTP). The tests use a folder instead. |
| `src/orbislink/qt/save_database.{h,cpp}` | Adds the row a console needs in its list of saves (`savedata.db`, SQLite) when a PS4 game's save is put on a console that does not list it. | Yes (the controller downloads and uploads the file). |
| `src/orbislink/saves/save_platform.{h,cpp}` | Tells a PS4 save from a PS5 save from what the files say — never from the game's name — and lists every sign it used. | No |
| `src/orbislink/saves/save_sealed_key.{h,cpp}` | Reads the clear part of the 96-byte sealed key (`pfsSKKey`): its keyset version and the oldest PS4 firmware that opens it. Cannot open the key. | No |
| `src/orbislink/pkg/sfo_parser.{h,cpp}` | Reads `param.sfo`; `SfoEditor` edits one in place without moving a byte it was not asked to; `patchSfoBytes` overwrites one value in place. | No |
| `src/orbislink/saves/save_sfo_params.{h,cpp}` | The `PARAMS` block of a PS4 save's `param.sfo`: user id, the console tie (HMAC of the OpenPSID), the title id copy — ported from Apollo Save Tool. | No |
| `src/orbislink/saves/save_decrypted.{h,cpp}` | A **decrypted** save folder (as Apollo, HTOS or GarlicTransfer export one): inspecting it, duplicating it, and rewriting the owner in a copy's `param.sfo`. The result says it still has to be encrypted by a console. | No |
| `src/orbislink/saves/stored_zip.{h,cpp}` | Writing and reading ZIP archives with nothing compressed ("stored"), the only kind the PS5 save helper takes and gives back. The reader trusts nothing in the archive. | No |
| `src/orbislink/saves/garlic_helper.{h,cpp}` | The optional re-sign through a jailbroken PS5: fetching GarlicTransfer's helper (pinned commit and SHA-256), starting it through the PS5's ELF loader, and running one job over its protocol. | Yes, a PS5 (TCP 9021 and 9023). |

`save_platform`, `save_sealed_key`, `save_sfo_params` and `save_decrypted`
are self-contained and tested on their own; the controller is being wired to
them while the page that shows their results is built, so the way the page
uses them is not described here yet.

## Data flow

### Back up (PS4 or PS5 game's save)

1. `SaveVault::scan` lists `/user/home/<user>/savedata/<TITLE>` and
   `/user/home/<user>/savedata_prospero/<TITLE>` over FTP, the game's
   `savedata_meta` folder for PS4 games, the console's USB drives and this
   PC's drives, and merges them with the vault. Each save gets a sync state
   (same, changed, older, only on the console, only in the vault, only on a
   USB drive).
2. `SaveVault::backup` downloads the image (and, for a PS4 game, its
   `<dir>.bin` key and its `savedata_meta` entries) into a `.incoming`
   folder, checks each size against the console's listing, and only then
   moves the earlier backup aside and the new one into place. At most 5
   backups of a save are kept (`kVersionsKept`).
3. Nothing is written on the console.

### Put back

- **PS4 game's save** (`SaveVault::restore`): uploads `sdimg_<dir>` and
  `<dir>.bin` into the user's `savedata/<TITLE>`, lists the folder again to
  check both arrived whole, then uploads the listing data into
  `savedata_meta/user/<TITLE>`. When the console has no row for the save,
  the controller adds one to its `savedata.db` (`SaveVault::dbEntry`,
  `save_database.*`), after keeping the console's own copy of the list in
  the vault.
- **PS5 game's save** (`SaveVault::restorePs5`): only over the same save
  (same user, game and name) already on the console. The image must start
  as a PS5 image (byte `0x02`); it is uploaded over `sdimg_<dir>` and checked
  by size. No row is added anywhere: a PS5 save the console does not have is
  refused, because adding one is not known to work.

Either sends the latest backup, or the earlier one `SaveVault::choose` made of
the `SaveInfo` (the page's *Which copy*, from `SaveVault::versions`). An
earlier one stays where it is in the vault, and nothing is pruned then:
only the console user's copy is noted as of that backup, so the save
reads as older than the PC's. Either is noted in `info.json` (made then for a
save copied into the vault by hand) with the dates the console gave the files,
once right before they take their places and again at the end: closed in
between, the app still knows which backup is there, and does not take an
older one for a new save.

The game must be closed: the controller leaves alone the game Remote Play's
discovery reports as running.

### Re-sign

See [RESIGNING_PIPELINE.md](RESIGNING_PIPELINE.md). In short:

- `save_decrypted.*` rewrites the owner of a **decrypted** folder's copy on
  the PC. Metadata only.
- `SaveVault::resignCopy` + `garlic::resignPs4Save` send a PS4 game's
  encrypted save from the vault to the helper on a jailbroken PS5 and keep
  what comes back as a new save in the vault, under the new owner's PSID.

## Safety rules the code keeps

- **Nothing half-written looks whole.** Backups land in `.incoming`,
  re-signed copies in `.incoming-resign`, duplicated folders in a hidden
  working folder, extracted ZIP entries in `.part` files; each is renamed
  into place only once complete and checked.
- **The original is only read.** Backing up reads the console; a
  decrypted-folder re-sign writes only a new copy; `resignCopy` reads the
  source backup and writes under another PSID.
- **Sizes are checked after every transfer**, both ways.
- **Names from outside are checked** before they become paths: save and
  title names must be plain names (`plainName`), `savedata_meta` entries
  must stay inside their folder (`safeRelative`), ZIP names must be relative
  without `..`, backslashes or drive letters (`safeZipName`).
- **Limits on what is read**: listing files over 4 MiB are not listing data;
  decrypted folders are capped (4 GiB, 20 000 files, 32 levels, 1 MiB
  `param.sfo`) and links are refused, never followed; the helper's messages
  are capped at 64 KiB and its result at 2 GiB.
- **A PS4 game's save and a PS5 game's save never meet**: their vault folders
  differ (`PS4/…`, `PS5/…`, `.vault/PS5/…`) and a PS5 game's save key starts
  with `ps5:`.

## Known limits

- A PS5 game's save cannot be re-signed (the vault refuses it; the helper
  job used is for PS4 games' saves).
- A PS5 game's save is not put where the console has none.
- A PS5 game's save shows no names of its own: its `param.sfo` is inside the
  encrypted image, so the page shows the game's name.
- Two different `enum class SavePlatform` exist in namespace `orbislink`
  (`save_platform.h`: the detector's verdict; `save_vault.h`: `Ps4`/`Ps5`).
  `saves_controller.cpp` needs both and reads the detector's under another
  name with a `#define SavePlatform DetectedSavePlatform` around its include.
  That works only while the file never calls `savePlatformName()`; renaming
  one of the two enums would remove the trap.
