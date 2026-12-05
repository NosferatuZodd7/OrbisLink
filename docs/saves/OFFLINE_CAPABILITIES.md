# What works offline

"Offline" means with this PC alone: no console on, no network. Everything
else needs a console's FTP server (GoldHEN, etaHEN …) and, for a real
re-sign, a jailbroken PS5 running GarlicTransfer's helper.

A PS4 game's save is the same format on a PS4 and on a PS5; the **PS4** and
**PS5** columns below are about the **game's** platform.

Legend: ✅ supported and tested · 🟡 supported and tested on synthetic files
or a fake console, not yet confirmed with real saves on a real console ·
➖ not offered (reason given).

| Operation | PS4 game's save | PS5 game's save | Offline? | Needs |
|---|---|---|---|---|
| See and delete what the vault holds | ✅ | ✅ | Yes | — |
| Read saves on a USB drive plugged into this PC (`PS4/SAVEDATA`) | ✅ | ➖ (a PS4 writes only PS4 games' saves there) | Yes | — |
| Tell a PS4 save from a PS5 save, with every sign listed | 🟡 | 🟡 | Yes | the image, its `.bin` and/or a decrypted `param.sfo` |
| Read the sealed key's keyset and the oldest PS4 firmware it needs | 🟡 | 🟡 keyset only (the table is PS4 firmware) | Yes | the `.bin`, or the image (key at `0x800`) |
| Read an image's superblock (PFS version, block size) and spot damage | 🟡 | 🟡 | Yes | the image |
| Read and edit a decrypted save's `param.sfo` (in place, nothing else moves) | ✅ | ✅ | Yes | a decrypted folder |
| Apollo's `PARAMS` patches (user id, OpenPSID HMAC, title id copy) | 🟡 | ➖ (PS4 layout) | Yes | a decrypted folder; the target console's OpenPSID for the HMAC |
| Duplicate a decrypted save folder safely | ✅ | ✅ | Yes | a decrypted folder |
| Offline metadata re-sign of a decrypted save (result still needs a console to encrypt it) | 🟡 | 🟡 | Yes | a decrypted folder, the new Account ID |
| Decrypt an encrypted save | ➖ | ➖ | No | a console (keys never published) |
| Encrypt a decrypted save back into an image (on the PC) | ➖ | ➖ | No | a console: see "Prepare for use" below |
| Re-sign an encrypted save on the PC | ➖ | ➖ | **Impossible** | the console's sealed-key keys; see [RESIGNING_PIPELINE.md](RESIGNING_PIPELINE.md#what-is-impossible-offline-and-why) |
| Scan a console's saves | 🟡 | 🟡 | No | the console's FTP |
| Back up to the vault | 🟡 | 🟡 | No | the console's FTP (only reads the console) |
| Back up listing data and icon (`savedata_meta`) | 🟡 | ➖ (none outside the image) | No | the console's FTP |
| Put back over the same save | 🟡 | 🟡 | No | the console's FTP; the game closed |
| Put on a console that does not have the save | 🟡 (row added to `savedata.db`) | ➖ (not known to work; refused) | No | the console's FTP |
| Send to another console of the same PSN account | 🟡 | ➖ unless that console already has the save | No | the console's FTP |
| Re-sign for another PSN account with a jailbroken PS5 (optional) | 🟡 | ➖ (refused for now) | No | a jailbroken PS5 with its ELF loader on 9021; the helper downloaded once (internet) |
| "Prepare for use…" a decrypted save: re-signed copy encrypted **by a jailbroken PS5**, kept in the vault (`encrypted_by` noted), optionally sent | 🟡 | 🟡 (helper decides from `param.sfo`; unconfirmed) | No | a jailbroken PS5 with its ELF loader on 9021; the helper downloaded once (internet); the console's FTP to send |

What "offline" never includes:

- No OrbisLink operation decrypts or encrypts save contents on the PC.
- No key other than the public OpenPSID HMAC key is used; it ties metadata to
  a console and encrypts nothing.
