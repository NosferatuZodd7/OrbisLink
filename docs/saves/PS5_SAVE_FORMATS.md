# PS5 game saves — formats

What a PS5 game's own save is, where the console keeps it, what OrbisLink
can read of it on the PC and how the vault stores it.

A PS5 keeps **two kinds** of saves:

- **PS4 games' saves** (a `CUSA…` game running on the PS5): kept exactly as
  a PS4 keeps them, in `/user/home/<user>/savedata` with their list in
  `/system_data/savedata/<user>/db/user/savedata.db`. Everything in
  [PS4_SAVE_FORMATS.md](PS4_SAVE_FORMATS.md) applies, and the vault treats
  them as PS4 saves: one PS4 game's save of one PSN account is the same
  backup whether it came from a PS4 or a PS5.
- **PS5 games' saves** (`PPSA…` and the other PS5 series), described here.
  They are not interchangeable with the PS4 version's saves of the same game.

None of the PS5 layout below has been confirmed by OrbisLink on a real PS5
yet. It comes from GarlicTransfer's and garlic-worker's source (GPL-3.0) and
is tested against a fake console in [TESTING.md](TESTING.md).

## On the console

```
/user/home/<user>/savedata_prospero/<TITLE_ID>/sdimg_<dir>     the encrypted image, key inside
/system_data/savedata_prospero/<user>/db/user/savedata.db       the user's list of PS5 saves
```

- There is **no `<dir>.bin`**: the sealed key is inside the image.
- OrbisLink reads **no listing data** for PS5 games' saves: their
  `param.sfo` is inside the encrypted image, so the page names them after the
  game.
- An `sdimg_sce_bu_…` file, should a PS5 keep one, is not taken for another
  save.

Code: `SaveVault::consoleProsperoDir`, the PS5 part of `SaveVault::scan`
(`src/orbislink/saves/save_vault.cpp`).

## The image (`sdimg_<dir>`)

| Offset | Size | Meaning | PS5 value |
|---|---|---|---|
| `0x000` | u64 LE | PFS version | `2` (a PS4 image: `1`) |
| `0x008` | u64 LE | magic | `20130315` |
| `0x020` | u32 LE | block size | power of two, 4 KiB–1 MiB |
| `0x800` | 0x60 | sealed key `pfsSKKey` | same layout as a PS4 `.bin` |
| `0xC00` | — | `PS5PARAM` blob | holds the save's `param.sfo`, **encrypted** |

- The sealed key at `0x800` is the same 96-byte structure as a PS4 key file
  (magic, keyset version, IV, encrypted key, SHA-256); see
  [PS4_SAVE_FORMATS.md](PS4_SAVE_FORMATS.md#the-sealed-key-dirbin). The
  keyset-to-firmware table is PS4 firmware and says nothing about a PS5.
- GarlicTransfer looks for the magic in a small window after `0x800`: a key
  found a few bytes off means the file was changed in transfer (an FTP
  client in text mode, say). OrbisLink reports that as damage; a version-2
  image without the key there is damaged too.
- On a console the `PS5PARAM` blob at `0xC00` is encrypted; garlic-worker
  reads the real `param.sfo` out of it on the console through `/dev/pfsctl`
  (`src/ps5/savedata.c`). Only a `PS5PARAM` found **in the clear** counts as
  a (weak) PS5 sign; its absence says nothing.

Sources: GarlicTransfer `poc/local_worker/src/ps5/chives.c` and
`savedata.c` (`detect_is_ps4`, the key at `0x800`, the `0xC00` blob);
code: `inspectImage`, `src/orbislink/saves/save_platform.cpp`.

The vault itself uses a lighter check before putting a PS5 game's image back:
its first byte must be `0x02` (`isPs5Image`, `save_vault.cpp`).

## The save's `param.sfo` (decrypted)

Readable only in a decrypted export (`sce_sys/param.sfo`):

| Key | PS5 form | PS4 form, for comparison |
|---|---|---|
| `FORMAT` | text `ppr` | text `obs` |
| `ACCOUNT_ID` | format `0x0004`, 8 raw bytes | format `0x0404`, 8-byte integer |

The 8 bytes are the same account number, little-endian, either way; only the
format code differs (`SfoAccountFormat`, `src/orbislink/pkg/sfo_parser.h`).
When OrbisLink rewrites `ACCOUNT_ID` it keeps the format the file has. A
decrypted PS5 export may carry a `chives.json` beside it (GarlicTransfer).

## Title ids

| Prefix | Sign |
|---|---|
| `CUSA` | PS4 (weak) |
| `PPSA`, `ECAS`, `ELAS`, `ELJM`, `ELJS` | PS5 (weak) |
| `PCAS`, `PCJS`, `PCKS`, `PLAS`, `PLJS`, `PLJM` and others | neutral: began on PS4, seen on PS5 too |

A title id is never enough on its own (`SavePlatformDetector::titleIdSign`).

## In the vault

PS5 games' saves have folders of their own, so they never meet a PS4 game's
save of the same names:

```
<vault>/PS5/SAVEDATA/<PSID>/<TITLE_ID>/<dir>                  the latest backup's image (key inside)
<vault>/.vault/PS5/<PSID>/<TITLE_ID>/<dir>/info.json          as for a PS4 game's save
<vault>/.vault/PS5/<PSID>/<TITLE_ID>/<dir>/<YYYYMMDD-HHMMSS>/ earlier backups (up to 4)
```

The save's internal key (`SaveInfo::key()`) starts with `ps5:`.

The PSID of a PS5 game's save comes from the console user's link to an
Account ID, or from what most of that user's PS4 games' saves say: the
image's own `ACCOUNT_ID` is encrypted and cannot be read.

## Backing up and putting back

- **Backup**: the image alone is downloaded and its size checked against
  the console's listing. An image that does not start with `0x02` is kept
  but logged.
- **Putting back** (`SaveVault::restorePs5`) only goes **over the same save
  already on the console**: same user, same game, same name. The game must be
  closed. The image is uploaded and its size checked.
- **Refused**: putting a PS5 game's save on a console (or user) that does not
  have it. It would also need its row in `savedata_prospero`'s
  `savedata.db`, and adding one is not known to work. The message tells the
  user to start the game once, save, close it, and put the backup back then.
- **Refused**: re-signing a PS5 game's save (see
  [RESIGNING_PIPELINE.md](RESIGNING_PIPELINE.md)).

## What is confirmed on hardware

| Fact | State |
|---|---|
| `savedata_prospero` layout, key at `0x800`, version 2 | From GarlicTransfer / garlic-worker source; tested against a fake console only |
| Copying an image back over its own save is safe | Assumed by the code (the one case it allows); not yet confirmed on a real PS5 |
| `FORMAT` `ppr`, `ACCOUNT_ID` `0x0004` | From GarlicTransfer source; checked with synthetic files only |
