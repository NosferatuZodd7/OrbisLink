# Save features — tests

Which tests cover the save features, what each one proves, and what only a
real console can prove. All of them run without a console, without a
network and without any real save: the bytes are synthetic, made to match
the published layouts (`tests/save_fixtures.h`), and the console is a folder
or a fake helper on `127.0.0.1`.

## Running them

```
cmake -S . -B build
cmake --build build
ctest --test-dir build --output-on-failure -R "test_save|test_stored_zip|test_garlic_helper|test_sfo"
```

`test_save_database` is built only with the Qt interface (it needs Qt 6 Sql);
the others need only the core. On 2026-12-04 all nine passed on Linux.

## What each test proves

### `test_save_vault` — the vault (`tests/test_save_vault.cpp`)

The console is a folder behind `SaveRemote`.

| Test | Proves |
|---|---|
| `scan_backup_change_delete` | A save is found, backed up, seen as changed after the console writes it, and removed from the vault. |
| `a_lost_save_goes_back_whole` | A save the console lost (files and listing data gone) goes back whole, reads as the same as the vault's afterwards, and its `savedata.db` row has the right game, names, user and account. |
| `putting_back_checks_the_user_and_the_sizes` | Putting back refuses an unknown user and reports a short upload. |
| `the_save_list_row_counts_blocks_of_32_kib` | The `savedata.db` row counts the size in 32 KiB blocks. |
| `real_layout_with_system_backups_and_a_linked_user` | `sce_bu_` copies go with their save; `savedata_meta` entries that are files (not folders) are read; a linked user's PSID is used. |
| `a_save_goes_to_another_console_of_the_same_psid` | A save backed up on one console goes to the user of the same PSID on another (PS4 → PS5), with its listing data. |
| `a_users_psid_comes_from_its_other_saves` | A user's PSID is taken from what most of its saves say. |
| `a_short_download_is_reported` | A download shorter than the listing fails and keeps nothing. |
| `a_partial_listing_never_replaces_a_whole_one` | A set of listing data with a file missing does not replace a whole set kept before. |
| `a_resigned_copy_is_a_new_save_of_the_other_account` | `resignCopy` (with a fake re-signer) makes a new save under the new PSID, its listing `param.sfo` carrying the new `ACCOUNT_ID`, the source untouched. |
| `a_resign_that_cannot_be_done_leaves_nothing` | A failed or refused re-sign leaves no file or folder behind. |
| `an_earlier_backup_goes_back_and_the_others_stay` | An earlier backup chosen goes back with its own listing data, what the console had is kept first, no backup is lost wherever the app closes nor the older one taken for a new save, and the save then reads as older, the same or changed as it is. |
| `which_backup_the_console_has_is_not_guessed_by_size` | A save copied into the vault by hand, with no `info.json`: which backup the console has is said only once one was sent, also when all have one size. |
| `an_earlier_backup_of_a_ps5_game_goes_back` | The same for a PS5 game's save. |
| `only_the_last_backups_are_kept` | At most 5 backups of a save are kept. |
| `saves_copied_from_a_usb_drive_are_read` | A PS4's USB copy dropped into the vault is read. |
| `earlier_backups_move_to_the_ps4_layout` | Backups of the earlier layout move to `PS4/SAVEDATA`. |
| `saves_on_a_usb_drive_of_this_pc_are_shown_and_backed_up` | A drive of this PC with `PS4/SAVEDATA` is read and backed up from, never written. |
| `saves_on_the_consoles_usb_drive_are_backed_up_from_it` | The console's `/mnt/usbN` saves are backed up over FTP. |
| `ps5_game_saves_are_scanned_and_kept_apart_from_ps4_ones` | `savedata_prospero` saves are found, backed up to `PS5/SAVEDATA`, and never merged with a PS4 game's save of the same names. |
| `a_ps5_game_save_goes_back_over_itself` | A PS5 game's save goes back over the same save and is checked by size. |
| `a_ps5_game_save_is_not_put_where_the_console_lacks_it` | It is refused where the console does not have that save. |
| `a_ps5_game_save_is_not_resigned` | `resignCopy` refuses a PS5 game's save. |
| `an_encrypted_save_from_a_decrypted_one_is_kept_and_goes_back` | `importEncrypted` ("Prepare for use") keeps a PS4 game's save encrypted from a decrypted one as the latest backup of that PSID, with the decrypted `param.sfo` and icon as its listing data and `encrypted_by` in `info.json` (read back as `SaveInfo::encryptedBy`); a second import keeps the first as an earlier backup; the result goes to a console user of that PSID with its listing data and its `savedata.db` row. |
| `an_encrypted_import_checks_what_it_keeps` | A PS5 image said to be a PS4 save, a PS4 save without its key, or an unsafe name leaves nothing; a PS5 game's save goes to `PS5/SAVEDATA` as its image alone. |

### `test_save_database` — the console's list of saves (`tests/test_save_database.cpp`)

| Test | Proves |
|---|---|
| `a_missing_save_gets_its_row_once` | A missing row is added once, not twice. |
| `a_listed_save_is_only_no_longer_marked_broken` | A row already there is only un-marked as broken. |
| `an_unknown_layout_changes_nothing` | A database of another layout is left alone. |
| `a_ps5_list_of_ps4_saves_takes_the_row_too` | A PS5's list of PS4 games' saves takes the same row. |
| `the_owner_is_the_account_most_saves_name` | The owner written is the account most rows name. |

### `test_save_platform` — PS4 or PS5 (`tests/test_save_platform.cpp`)

| Test | Proves |
|---|---|
| `elden_ring_ps4_and_ps5_never_confused` | A PS4 and a PS5 save of the same game are each confirmed (confidence ≥ 90) by their own signs. |
| `swapped_title_ids_are_ambiguous` | A title id that contradicts the files gives *Ambiguous*, not a guess. |
| `folder_kind_contradictions_are_ambiguous` | `savedata` vs `savedata_prospero` contradicting the files gives *Ambiguous*. |
| `strong_signs_disagreeing_are_ambiguous` | Two strong signs that disagree give *Ambiguous*. |
| `regional_title_ids` | Only `CUSA` and the PS5 series lean; the older regional series stay neutral. |
| `title_alone_is_only_a_lean` | A title id alone never confirms. |
| `one_strong_sign_is_not_confirmed` | One strong sign is *Unknown* with a lean, not confirmed. |
| `game_name_is_ignored` | The game's name plays no part. |
| `decrypted_param_sfo` | `FORMAT` and `ACCOUNT_ID`'s format confirm from a decrypted `param.sfo`. |
| `truncated_and_garbage_images_are_corrupted` | Short, garbage, impossible-block-size and moved-key images are *Corrupted*. |
| `unknown_pfs_version_is_unsupported` | A PFS version other than 1 or 2 is *UnsupportedFormat*. |
| `folder_kind_from_console_path` | `savedata_prospero` is never read as `savedata`. |

### `test_save_sealed_key` — `pfsSKKey` (`tests/test_save_sealed_key.cpp`)

| Test | Proves |
|---|---|
| `parses_a_sealed_key` | Magic, keyset, IV, encrypted key and SHA-256 at their offsets. |
| `firmware_table` | Keysets 1–10 give Apollo's firmware; others give unknown. |
| `keyset_is_sixteen_bits` | The keyset is a 16-bit little-endian value. |
| `rejects_bad_keys` | A short buffer or wrong magic is refused. |
| `reads_a_companion_file_of_exactly_96_bytes` | A `.bin` must be exactly 96 bytes. |
| `reads_the_key_inside_a_ps5_image` | The key at `0x800` of a PS5 image is read. |

### `test_sfo` and `test_save_sfo_edit` — `param.sfo` (`tests/test_sfo.cpp`, `tests/test_save_sfo_edit.cpp`)

| Test | Proves |
|---|---|
| `reads_text_entries`, `rejects_invalid_magic`, `rejects_short_file`, `ignores_out_of_bounds_entry`, `implausible_entry_count` | The reader's basics and its refusals. |
| `patches_the_account_id_in_place` | `patchSfoBytes` rewrites `ACCOUNT_ID` without moving any other byte. |
| `refuses_a_patch_that_does_not_fit` | A value that does not fit its room is refused and the file left as it was. |
| `reads_every_entry_with_its_format` | `SfoEditor` reads every entry with its format, length and room. |
| `loading_is_strict` | Entries outside the file, lengths over their room and duplicate keys reject the file. |
| `typed_setters_never_resize` | Every setter writes inside the entry's room; the file never grows or shrinks. |
| `account_id_in_both_formats` | `ACCOUNT_ID` reads and writes in `0x0404` (PS4) and `0x0004` (PS5), keeping the format. |
| `invalid_account_ids_are_refused` | Not 16 hex digits, all zeros, or a wrong-size entry are refused. |
| `account_number_and_stored_hex` | Account number ↔ stored hex both ways. |
| `hmac_sha256_vectors` | The core's HMAC-SHA256 matches RFC 4231 test cases 1 and 6. |
| `apollo_params_patches` | User id, OpenPSID HMAC (value computed independently) and title id copy each change only their bytes; `PARAMS` of `0x50` bytes or less is left alone. |

### `test_save_decrypted` — decrypted folders (`tests/test_save_decrypted.cpp`)

| Test | Proves |
|---|---|
| `inspects_a_decrypted_ps4_save` | A PS4 export is recognised, with its names, owner and platform. |
| `inspects_a_decrypted_ps5_save_and_reports_no_keystone` | A PS5 export is recognised; a missing keystone is a note, not a failure. |
| `missing_sce_sys_is_not_a_save` | No `sce_sys/param.sfo`, no save. |
| `duplicate_preserves_the_original_byte_for_byte` | A duplicate is byte-for-byte the original, and the original is untouched. |
| `resign_changes_only_the_intended_bytes` | The metadata re-sign changes only `ACCOUNT_ID`, says "metadata only" and `needsConsoleEncryption`. |
| `resign_with_apollo_fields` | With the `PARAMS` extras, only those ranges change too. |
| `invalid_account_ids_copy_nothing` | A bad Account ID copies nothing. |
| `interrupted_copy_leaves_nothing` | A cancel mid-copy leaves nothing at the destination. |
| `size_caps_and_links` | Size, file-count and depth caps hold; links are refused. |

### `test_stored_zip` — stored ZIP (`tests/test_stored_zip.cpp`)

| Test | Proves |
|---|---|
| `crc32_matches_the_standard_check_value` | CRC-32 of `"123456789"` is `0xCBF43926`. |
| `names_that_leave_the_folder_are_not_safe` | `..`, absolute paths, backslashes, drive letters and control characters are refused. |
| `a_written_archive_reads_back_whole` | Write then read gives the same files. |
| `the_writer_refuses_bad_input` | No files, an unsafe or duplicate name, a missing file, a file changed between plan and write, or a sink that gives up stop the writer. |
| `the_reader_refuses_what_it_should` | Compressed, encrypted or data-descriptor entries, unsafe names, a file that is not a ZIP or is cut short, a size that runs into the directory and ZIP64 markers are refused; a wrong CRC fails at extraction and leaves no file. |

### `test_garlic_helper` — the PS5 helper's client (`tests/test_garlic_helper.cpp`)

A fake helper on a free local port plays the `garlic-local-v1` script.

| Test | Proves |
|---|---|
| `job_ids_are_lowercase_uuids` | Job ids are fresh lower-case UUIDs. |
| `a_save_goes_to_the_helper_and_comes_back_resigned` | The full job: greeting, job with the account, file request, stored ZIP up, result ZIP down, `result_ok`, `done`; the image and key extracted. |
| `a_failed_job_says_why` | A `failed` status gives the helper's reason. |
| `another_protocol_is_refused` | A greeting with another protocol is refused. |
| `the_greeting_is_read_by_a_probe` | `probeHelper` reads platform, instance and capabilities. |
| `oversized_and_malformed_messages_are_refused` | Over-size or non-JSON messages stop the job. |
| `a_message_for_another_job_stops_it` | A message for another job id stops it. |
| `a_connection_closed_mid_transfer_leaves_nothing` | A dropped connection leaves no result file. |
| `results_out_of_bounds_or_out_of_turn_are_refused` | A result too big, sent before the files were asked for, a `done` without a result, or a result that is not the save (only the key) is refused. |
| `a_cancel_stops_the_wait_at_once` | Cancelling stops the wait at once. |
| `bad_input_stops_before_connecting` | A bad account or an unsafe or `.bin` save name stops before any connection; a file that is not the helper fails `helperFileValid`. |
| `a_decrypted_save_goes_whole_and_comes_back_encrypted` | "Prepare for use": the `encrypt` job carries `savename`, `saveblocks` and `account_id`; the archive holds every file of the decrypted folder at its place in the tree (`sce_sys/…`, sub-folders), and the PS4 result (image `0x01`, 96-byte `pfsSKKey`) is checked and written; the folder sent is untouched. |
| `no_saveblocks_is_left_to_the_helper_and_a_ps5_image_is_taken` | Without blocks no `saveblocks` is sent; a PS5 result (image `0x02`, key at `0x800`, no `.bin`) is taken. |
| `a_result_that_is_not_an_encrypted_save_is_refused` | A PS4 image without its key, a key without the magic, a PS5 image with a `.bin`, the decrypted bytes sent back, or an extra file are refused and nothing is left. |
| `what_cannot_be_sent_stops_before_connecting` | A bad account, an unsafe or `.bin` save name, a folder without `sce_sys/param.sfo`, or a link inside the folder stop before any connection. |
| `saveblocks_are_counted_as_the_helper_counts_them` | `saveBlocksFor`: 64 KiB blocks, 1 MiB to spare, never under the helper's 32 MiB. |

## Not covered by any test

- `garlic::downloadHelper` (needs the internet) and `garlic::startHelper`
  (needs a PS5's ELF loader). `helperFileValid` is covered only by its
  refusal.
- The controller and the page (`saves_controller.*`, `SavesView.qml`,
  `PrepareSaveDialog.qml`). "Prepare for use" was run end to end in the app
  against a stand-in helper on `127.0.0.x:9023` and the mock console (encrypt,
  keep in the vault, send to the PS4 mock), not in an automated test.

## What needs real hardware

| To confirm | Needs |
|---|---|
| Backup and putting back of PS4 games' saves, listing data restoring names and icons, the `savedata.db` row | A jailbroken PS4 and a PS5 with FTP |
| The `savedata_prospero` layout; a PS5 game's save put back over itself loads in the game | A jailbroken PS5 with FTP |
| Platform detection and sealed-key reading on real saves (real images, real `.bin` files, real decrypted exports) | Real saves from both consoles |
| The real helper: download, start through the ELF loader, a re-sign of a PS4 game's save, the result loading under the new account | A jailbroken PS5 with an ELF loader on 9021, internet once |
| A decrypted folder re-signed offline, then encrypted by a console tool, loading in the game | A jailbroken console and a console tool that imports decrypted saves |
| "Prepare for use": the real helper's `encrypt` on a decrypted PS4 game's save and on a PS5 game's save (with and without `chives.json`), the blocks asked for when `param.sfo` has no `SAVEDATA_BLOCKS`, the result loading in the game for that account after it is sent | A jailbroken PS5 with an ELF loader on 9021, then a PS4 or PS5 with FTP |
