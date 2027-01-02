# Third-party notices

OrbisLink is licensed under the **GNU Affero General Public License, version 3
or later** (see [`LICENSE`](LICENSE)).

This file lists the work OrbisLink stands on and what was taken from each.
The notices that were already in the project stay where they are and are not
repeated here:

- the **Licence** section of [`README.md`](README.md#licence) — chiaki-ng
  (AGPL-3.0), Figtree, JetBrains Mono and the themes' typefaces (SIL OFL 1.1), Lucide (ISC), the
  7-Zip command-line program (GNU LGPL with the unRAR restriction),
  LibOrbisPkg (LGPL-3.0), PS4 PKG Tool (GPL-3.0), easy-ps2-fpkg, PS Classics
  fPKG Builder, PS2-Configs, the cheat and patch repositories, the homebrew stores, and
  the sources consulted for the protocols;
- the copyright files kept inside [`third-party/`](third-party);
- *Settings → About OrbisLink → With thanks to* in the app
  (`qml/orbislink/AboutPage.qml`).

The rest of this file covers the **save features** (save vault, platform
detection, decrypted saves, re-signing) and what the optional **NOVA
pairing** build links.

## Code ported into OrbisLink

### Apollo Save Tool — bucanero/apollo-ps4, GPL-3.0

https://github.com/bucanero/apollo-ps4 (read at commit
`83e9912b31fa06ad59cbc24dd17ba31e06cb406d`)

Rewritten in C++ in OrbisLink, not copied as files:

| What | From | Into |
|---|---|---|
| The layout of a save's `PARAMS` block (`struct sfo_param_params_s`) and the logic of `sfo_patch_user_id`, `sfo_patch_psid` and `sfo_patch_titleid`, including "only when `PARAMS` is longer than `0x50` bytes" | `source/sfo.c` | `src/orbislink/saves/save_sfo_params.{h,cpp}` |
| The keyset-version → oldest PS4 firmware table (`get_fw_by_pfskey_ver`) | `source/orbis_jbc.c` | `sealedKeyMinimumPs4Firmware`, `src/orbislink/saves/save_sealed_key.cpp` |

The HMAC-SHA256 itself is OrbisLink's own, over its own SHA-256. The HMAC key
value (the "param.sfo OpenPSID HMAC-SHA256 Key") is published on
psdevwiki.com (`ps4/Keys`) and carried by Apollo as well; it is public and is
not a console secret.

Followed, not ported: the row Apollo adds to a console's `savedata.db` when it
creates a save, which OrbisLink writes with its own code
(`src/orbislink/qt/save_database.cpp`), and the layout of the console's trophy
list.

GPL-3.0 code may be combined with code under the GNU AGPL-3.0 (section 13 of
each licence); the combined work is distributed under the AGPL-3.0, with the
GPL-3.0 terms applying to the ported parts.

## Data carried by OrbisLink

### PS2-Configs — Exodius/PS2-Configs, the Unlicense (public domain)

https://github.com/Exodius/PS2-Configs

The emulator settings and Lua scripts some PS2 games need, collected by its
authors, are in `src/orbislink/fpkg/classic_known_games.h`, written by
`scripts/make-classic-games.py`. The ones they marked as not tested are left
out. The 16:9 patches are not part of OrbisLink: they are read from the
emulator files each user downloads. Neither are the patches of PCSX2's
collection (https://github.com/PCSX2/pcsx2_patches), which states no licence
and whose people did not write them. Each time the settings of a PS2 game are
opened, and as a game is converted with such a patch, the app asks GitHub for
the one file of that disc, unless it has a copy less than three days old: the
disc's serial and the checksum of its program are in the address. Beside each
patch the app shows its author when the file names one, and what the file says
of it, where the credit of many of the others is.

## Linked only in builds with NOVA pairing

Builds configured with `-DORBISLINK_WITH_NOVA=ON` (off by default, and off in
the published packages) link NOVA-SDK's client statically. A binary built that
way carries NOVA-SDK's Apache-2.0 licence and NOTICE, and the MIT notice of
the JSON library it brings, with the AGPL-3.0; Apache-2.0 and MIT code may be
combined with code under the AGPL-3.0 (version 3 of the GPL family).

| | |
|---|---|
| Project | [NOVA-SDK](https://github.com/NosferatuZodd7/NOVA-SDK), Apache License 2.0 (`LICENSE` and `NOTICE` at its root), Copyright 2026 NosferatuZodd7 and NOVA-SDK contributors |
| Commit | the one `NOVA_SDK_COMMIT` names in `CMakeLists.txt` |
| Used | the client library (`nova::client`) and its protocol code, in `orbislink-gui` and `orbislink-cli`; its mock Bridge in the tests only |
| Brings | [nlohmann/json](https://github.com/nlohmann/json) 3.11.3, MIT, Copyright (c) 2013-2023 Niels Lohmann (header-only, `third_party/nlohmann/` in NOVA-SDK) |

NOVA-SDK's `NOTICE`, carried as Apache-2.0 §4(d) asks:

```
NOVA-SDK
Copyright 2026 NosferatuZodd7 and NOVA-SDK contributors

Licensed under the Apache License, Version 2.0 (see LICENSE).

This product bundles nlohmann/json 3.11.3 (third_party/nlohmann/json.hpp),
Copyright (c) 2013-2023 Niels Lohmann, licensed under the MIT License
(third_party/nlohmann/LICENSE.MIT). See THIRD_PARTY_NOTICES.md.
```

## Carried by the Windows installer

### FFmpeg, GNU LGPL version 3 or later

https://ffmpeg.org/. Its DLLs (`avcodec`, `avformat`, `avutil` and the ones
they need) go beside `orbislink-gui.exe`, unchanged, for the video of Remote
Play and the recordings; its licence goes with them (`LICENSE-FFmpeg.txt`).
They can be replaced by others of the same version. The AppImage and a build
of your own use the system's FFmpeg instead. *Settings → About OrbisLink*
says which one is running, and its licence.

| | |
|---|---|
| Version | 9.1, from the `release/9.1` branch: `n9.1-7-gb19b76de55`, commit [`b19b76de55`](https://github.com/FFmpeg/FFmpeg/commit/b19b76de55) |
| Licence | GNU LGPL, version 3 or later: a build without FFmpeg's GPL parts |
| Source | that commit, https://github.com/FFmpeg/FFmpeg |
| Built by | [BtbN/FFmpeg-Builds](https://github.com/BtbN/FFmpeg-Builds), `autobuild-2026-11-30-12-45`; the same tag has the scripts and the list of the libraries inside it |
| File | `ffmpeg-n9.1-7-gb19b76de55-win64-lgpl-shared-9.1.zip` |
| SHA-256 | `6a8af335105d39a89a4314b03d913e5e2d37a54301ba3c88e9d4a02b04fdced7` |

`scripts/fetch-ffmpeg.sh` fetches it and stops the build when the file is not
this one.

## In the tests only

`tests/fixtures/transfer/transfer-v1.json`, the orbislink-transfer/1 test
vectors, copied unchanged from NOVA-SDK (`protocol/testvectors/`); provenance
and checksum in `tests/fixtures/transfer/README.md`. It is not built into any
binary or package.

| | |
|---|---|
| Project | [NOVA-SDK](https://github.com/NosferatuZodd7/NOVA-SDK), Apache License 2.0 |
| Used | read by `tests/test_transfer.cpp` |

## Downloaded at run time, not shipped

### GarlicTransfer's local save helper — earthonion, GPL-3.0

`garlic-local-worker.elf`, a payload for a jailbroken PS5, used only by the
optional *Re-sign with a jailbroken PS5* (its `resign` operation) and
*Prepare for use…* on a decrypted save (its `encrypt` operation). **It is not part of OrbisLink and is
not in any OrbisLink package.** When the user agrees, OrbisLink downloads it
once from this exact commit and keeps it only if it is this exact file:

| | |
|---|---|
| Project | https://github.com/earthonion/GarlicTransfer (GPL-3.0, `LICENSE` at its root and in `poc/local_worker/`) |
| Commit | `44126f8eb4167804335894c8558e6e6302daed0f` |
| Path | `poc/local_worker/garlic-local-worker.elf` |
| Size | 230 672 bytes |
| SHA-256 | `16afabc222e24362ec47b95560c6b39c2bd242285cb6a662ecd57c91a5e6efac` |

Its source, under the GPL-3.0, is in the same commit
(`poc/local_worker/src`, with `UPSTREAM.md` naming garlic-worker v1.6.6 as
its origin). OrbisLink only speaks its protocol (`garlic-local-v1`) from its
own code (`src/orbislink/saves/garlic_helper.{h,cpp}`,
`src/orbislink/saves/stored_zip.{h,cpp}`).

### ps5upload's converter — phantomptr, GPL-3.0-or-later

`ps5upload-engine`, which makes a PS5 package or image of a game folder. **It is
not part of OrbisLink and is not in any OrbisLink package**; none of its code is.
When a PS5 game is converted and no converter is there, OrbisLink downloads it from its
author's release, runs it as a program of its own (`convert … --json`), and only
if it is this exact file:

| | |
|---|---|
| Project | https://github.com/phantomptr/ps5upload (GPL-3.0-or-later, `LICENSE` at its root); its source is at the same tag |
| Release | `v14.0.25`, `ps5upload-engine-14.0.25-<system>` |
| SHA-256, `windows-x64.exe` | `2af26e0853e471f1bc2e98d563f2e6a9ba40a4fb96bd75e6f7043ed7a2fff32b` |
| SHA-256, `windows-arm64.exe` | `38678f75d6a78e6eb2029bc5f098a9833c4482eb760af103979ea26b41fd5d55` |
| SHA-256, `linux-x64` | `ad8989013f24d82b1029db0cc1d1359b5d5605e9b72f6f2f922da15055568571` |
| SHA-256, `linux-arm64` | `ec5579c35a2530b52f7d13c260c2026f9bdf2738d364dede171df549ca526f08` |
| SHA-256, `macos-arm64` | `d6e71117021f2278433c7c11171be9beec7001a0ae273258def1c38cee94bc53` |
| SHA-256, `macos-x64` | `f34b756d9a6d48d315b1ab183f18456992eeac67d752333e57e321fa3665df87` |

## Used as references only (no code taken)

Read to learn file layouts and how save tools work; OrbisLink's code for these
facts is its own, and source files cite where each fact came from.

| Project | Licence | What was learned |
|---|---|---|
| [garlic-worker](https://github.com/earthonion/garlic-worker), earthonion | GPL-3.0 | PS5 save image layout (PFS superblock, sealed key at `0x800`, `PS5PARAM` at `0xC00`), `FORMAT` `obs`/`ppr`, how a console unwraps a sealed key (`/dev/pfsmgr`) — also read in GarlicTransfer's copy under `poc/local_worker/src/ps5/` |
| [HTOS](https://github.com/hzhreal/HTOS) | GPL-3.0 | The 0x60-byte `pfsSKKey` layout (`utils/orbis.py`); relays to a jailbroken console |
| HTOS-web | no licence file | Relays to a jailbroken console through garlic-worker |
| PSFSKKey, cfwprpht | no licence file | The sealed-key unwrapping algorithm, which needs console keys that are not published (`Program.cs`); OrbisLink does not implement it |
| [XenoSaves](https://github.com/XENOKING123/XenoSaves) (a fork of GarlicTransfer) | no licence file for its additions | How encrypted images are fetched and decrypted on a server or a local PS5 helper |
| [PSVIETHOA FPKG Builder](https://github.com/thanhsondev/PSVIETHOA-FPKG-Builder) | no licence file at its root | Relays save work to a PS5 daemon (garlic-savemgr) |

## Keys

OrbisLink carries no console key, leaked key or undocumented key. The one key
in its save code is the public OpenPSID HMAC key above, which ties metadata to
a console and encrypts nothing. See
[`docs/saves/RESIGNING_PIPELINE.md`](docs/saves/RESIGNING_PIPELINE.md#what-is-impossible-offline-and-why).

No Sony firmware, emulator or game is part of OrbisLink.
