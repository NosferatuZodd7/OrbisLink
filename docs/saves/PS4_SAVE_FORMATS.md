# PS4 game saves — formats

What a PS4 game's save is, where the console keeps it, what OrbisLink can
read of it on the PC and how the vault stores it. A PS5 keeps its PS4 games'
saves exactly the same way (same folders, same list), so everything here
holds on a PS5 too. PS5 games' own saves are in
[PS5_SAVE_FORMATS.md](PS5_SAVE_FORMATS.md).

Sources are given next to each fact. "Code" means OrbisLink's own file; the
other projects were read at the commits listed in
[`../../THIRD_PARTY_NOTICES.md`](../../THIRD_PARTY_NOTICES.md).

## On the console

```
/user/home/<user>/savedata/<TITLE_ID>/sdimg_<dir>      the encrypted image
/user/home/<user>/savedata/<TITLE_ID>/<dir>.bin        its sealed key (96 bytes)
/user/home/<user>/savedata/<TITLE_ID>/sce_bu_…         the system's own backup copy of both
/user/home/<user>/savedata_meta/user/<TITLE_ID>/<entry> listing data: param.sfo and icon0.png
/system_data/savedata/<user>/db/user/savedata.db       the user's list of saves (SQLite)
```

- `<user>` is the console user's folder, 8 hex digits (`1a2b3c4d`).
- `<dir>` is the save's name as the game gives it (`SAVEDATA00`).
- `sce_bu_` files go with the save; they are not another save and are not
  backed up (`saveNameOf`, `save_vault.cpp`). A save with only its `sce_bu_`
  copies left shows broken on the console and is offered for sending back.
- `savedata_meta` entries are named after the save: `<dir>`, `<dir>_…` or
  `<dir>.…`, files on some systems and folders on others (`metaBelongsTo`,
  `save_vault.cpp`). They hold the save's listing `param.sfo` (in the clear)
  and its icon. Without them a console lists the save as *Unknown*, with no
  icon.
- A save whose files are there but has no row in `savedata.db` is not shown
  by the console. The row OrbisLink adds is the one Apollo Save Tool adds
  when it creates a save: game, save name, names, size in 32 KiB blocks,
  owner's account and user (`SaveDbEntry`, `save_vault.h`).

Code: `SaveVault::consoleSaveDir`, `consoleMetaRoot`, `saveDbPath`
(`src/orbislink/saves/save_vault.cpp`).

## The image (`sdimg_<dir>`)

A PFS file system image. Everything inside it — the game's files and the
save's own `param.sfo` — is encrypted. Only the first bytes, the
superblock, can be read on the PC:

| Offset | Size | Meaning | PS4 value |
|---|---|---|---|
| `0x00` | u64 LE | PFS version | `1` |
| `0x08` | u64 LE | magic | `20130315` |
| `0x20` | u32 LE | block size | a power of two, 4 KiB–1 MiB (32 and 64 KiB seen) |

An image is at least two blocks long. Anything else is reported as damaged.
Source: GarlicTransfer `poc/local_worker/src/ps5/chives.c` (`chives_from_header`);
code: `inspectImage`, `src/orbislink/saves/save_platform.cpp`.

A PS4 image has no sealed key inside it (at `0x800` there is no
`pfsSKKey`).

## The sealed key (`<dir>.bin`)

Exactly 96 (`0x60`) bytes:

| Offset | Size | Field |
|---|---|---|
| `0x00` | 8 | magic `pfsSKKey` |
| `0x08` | 8 | keyset version: a little-endian u16 at `0x08`, the rest zero |
| `0x10` | 16 | IV |
| `0x20` | 32 | encrypted key |
| `0x40` | 32 | SHA-256 |

It wraps the PFS volume key of the image. Unwrapping it needs keys held by
the console's security processor (see
[RESIGNING_PIPELINE.md](RESIGNING_PIPELINE.md#what-is-impossible-offline-and-why)),
so on the PC only the magic and the keyset version mean anything.

The keyset version tells the oldest PS4 firmware that can open the save
(Apollo Save Tool, `source/orbis_jbc.c`, `get_fw_by_pfskey_ver`):

| Keyset | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 | 9 | 10 |
|---|---|---|---|---|---|---|---|---|---|---|
| Oldest firmware | Any | 4.50 | 4.70 | 5.00 | 5.50 | 6.00 | 6.50 | 7.00 | 7.50 | 8.00 |

Anything else is shown as unknown. Bytes `0x0A`–`0x0F` not all zero are
reported (`reservedBytesSet`) but do not reject the key.

Sources: HTOS `utils/orbis.py` (`class PfsSKKey`); GarlicTransfer
`savedata.c`; code: `src/orbislink/saves/save_sealed_key.{h,cpp}`.

## The save's `param.sfo`

Two copies exist: one **inside the image** (encrypted, readable only on a
console) and one **in `savedata_meta`** (in the clear, the listing data).
A decrypted save folder has it at `sce_sys/param.sfo`.

Value formats in a `param.sfo` index (`src/orbislink/pkg/sfo_parser.h`):

| Code | Meaning |
|---|---|
| `0x0204` | UTF-8 text, NUL counted in the length |
| `0x0004` | "UTF-8 special": bytes without a terminator |
| `0x0404` | little-endian integer (4 bytes; 8 for a PS4 save's `ACCOUNT_ID`) |

Entries that matter for a PS4 save:

| Key | PS4 form | Meaning |
|---|---|---|
| `FORMAT` | text `obs` | a PS4 save (GarlicTransfer `worker.c`) |
| `ACCOUNT_ID` | `0x0404`, 8 bytes | the owner's PSN account number, little-endian |
| `TITLE_ID` | text | the game (`CUSA…`) |
| `SAVEDATA_DIRECTORY` | text | the save's name |
| `MAINTITLE`, `SUBTITLE`, `DETAIL` | text | what the console lists |
| `PARAMS` | `0x0004`, 1 KiB | ties the save to a user and a console (below) |

**Account ID and PSID.** OrbisLink keeps the Account ID as the 16 hex digits
of its 8 bytes in file order ("stored hex", lower-case). The PSID folder
name the PS4 uses on a USB drive is the same number written the usual way,
i.e. the stored hex byte-reversed (`SaveVault::psidOfAccountId`).

### `PARAMS`

Layout as Apollo Save Tool reads it (`source/sfo.c`, `struct sfo_param_params_s`):

| Offset | Size | Field |
|---|---|---|
| `0x00` | u32 | version |
| `0x04` | u32 | console user id |
| `0x08` | 32 | `psid_hmac`: HMAC-SHA256 of the console's 16-byte OpenPSID |
| `0x28` | u32 | counter id |
| `0x2C` | 16 | `title_id_1` |
| `0x3C` | 16 | `title_id_2` |

The HMAC key is the published "param.sfo OpenPSID HMAC-SHA256 Key"
(psdevwiki, also in Apollo's `sfo.c`). It is public, not a console secret:
it lets a PC tie the metadata to a console, not encrypt anything. Apollo,
and OrbisLink after it, only touch `PARAMS` when it is longer than `0x50`
bytes. Code: `src/orbislink/saves/save_sfo_params.{h,cpp}`.

## On a USB drive

*Settings → Application Saved Data Management → Copy to USB Storage Device*
on a PS4 writes:

```
PS4/SAVEDATA/<PSID>/<TITLE_ID>/<dir>       the image (without "sdimg_")
PS4/SAVEDATA/<PSID>/<TITLE_ID>/<dir>.bin   its key
```

OrbisLink reads this layout on the console's drives (`/mnt/usb0`–`usb7`,
over FTP) and on every drive of this PC that has a `PS4/SAVEDATA` folder at
its root. It only reads them.

## In the vault

The vault uses the same layout as a USB drive, so a PS4's own USB copy can be
dropped into it, plus a hidden `.vault` folder for what the console does not
keep:

```
<vault>/PS4/SAVEDATA/<PSID>/<TITLE_ID>/<dir>        the latest backup's image
<vault>/PS4/SAVEDATA/<PSID>/<TITLE_ID>/<dir>.bin    its key
<vault>/.vault/<PSID>/<TITLE_ID>/<dir>/info.json    names, dates, sizes, which users have which copy
<vault>/.vault/<PSID>/<TITLE_ID>/<dir>/.meta/       its savedata_meta entries (listing param.sfo, icon)
<vault>/.vault/<PSID>/<TITLE_ID>/<dir>/icon0.png    the icon shown on the page
<vault>/.vault/<PSID>/<TITLE_ID>/<dir>/<YYYYMMDD-HHMMSS>/   earlier backups (up to 4)
<vault>/.vault/console-lists/<user>/                the consoles' savedata.db as they were before an edit
<vault>/.cache/                                     game icons and names
```

- Listing data is kept only as a whole set with its `param.sfo` (a file
  starting with `\0PSF`); a set with a file missing never replaces a whole
  one kept from before.
- A backup made before listing data was kept has no `.meta`; backing the
  save up again from the console it is on brings it.
- A re-signed copy's `info.json` also says what it was made from
  (`resigned_from`: source PSID and backup stamp).

Code: `SaveVault::backup`, `restore`, `readVault`, `resignCopy`
(`src/orbislink/saves/save_vault.cpp`).

## What is confirmed on hardware

| Fact | State |
|---|---|
| Console layout of `savedata`, `sce_bu_` copies, `.bin` keys | Built from the other projects' source and tested against the fake console ([`../status.md`](../status.md) marks the vault 🟡) |
| `savedata_meta` listing data restoring names and icons | Tested against the fake console; not yet confirmed on a real one |
| `savedata.db` row making a save appear | Tested against the fake console; not yet confirmed on a real one |
| Superblock, sealed key layout, keyset table | From the other projects' source; checked with synthetic files only |
| `PARAMS` patches | Byte-exact against Apollo's layout; not checked on a console |
