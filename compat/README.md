# Firmware compatibility data

What the console-status panel says about a console's firmware, as data the
app reads (embedded at build time; nothing is fetched). Used only in builds
with `ORBISLINK_WITH_CONSOLE_ENV`.

- `ps4.json`, `ps5.json`: the tables the app embeds (`compat.qrc`). They
  hold names, firmware ranges and dates only: no sources, no links.
- `sources.json`: each chain's primary source. It stays in this repository
  for review and for `tests/test_compat_table.cpp`; the app never embeds
  or reads it.

## Rules

- A row is a **public, full chain**: a firmware range on which a documented
  chain gets from a stock console to running payloads. Vulnerability scopes,
  userland-only entry points, activators (HEN) and tools are not rows.
- `from` and `to` are both required and inclusive. No open ends: a range
  never claims firmware nobody documented.
- `names` are the chain's public names, shown as plain text. No links, no
  instructions, no personal names.
- Each row has one source in `sources.json`, under the platform and the
  row's first name: one primary document (a README or changelog) cited at
  a commit, as a citation and never a link:
  `<owner>/<repo>@<40-hex commit>:<path/file>` (no scheme, no host, no line
  anchor). `tests/test_compat_table.cpp` checks that form for every entry,
  accepts only the owners of the projects that were read for this table,
  and fails on a row without a source, a source without a row, or any
  `source` or `http` in an embedded file. Release pages, mirrors, forks and
  community ports are not sources, and are not rows.
- No link to an exploit, anywhere in the repository outside `third-party/`
  (`tests/no_exploit_links.cmake`).
- Every row has the `date` it was checked. A firmware the table does not
  cover is "not in this app's table", never "no public jailbreak".
- `latest` (the newest firmware the platform holder publishes) is added only
  with a primary source for it, in `sources.json` under `latest`, cited in
  the same form. Without it the app's update warning uses its generic form.

## Schema 1

```json
{ "schema": 1, "platform": "ps4" | "ps5", "updated": "YYYY-MM-DD",
  "latest": { "firmware": "x.yz", "date": "YYYY-MM-DD" },
  "chains": [ { "from": "x.yz", "to": "x.yz", "names": ["…"], "date": "YYYY-MM-DD" } ] }
```

`sources.json` (repository only):

```json
{ "ps4": { "<first name of a row>": "<owner>/<repo>@<40-hex commit>:<path/file>",
           "latest": "<owner>/<repo>@<40-hex commit>:<path/file>" },
  "ps5": { … } }
```

`latest` is optional. A file that does not parse fails the tests; at run
time the panel then says its data could not be read instead of guessing.

## Updating

Change a row only from a primary source read at a commit (confirm the commit
is in the project's own history, e.g. `git ls-remote` or a clone of that
repository), update its `date`, the file's `updated` and its citation in
`sources.json`, and run the tests.
