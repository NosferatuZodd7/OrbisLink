# Firmware compatibility data

What the console-status panel says about a console's firmware, as data the
app reads (embedded at build time; nothing is fetched). Used only in builds
with `ORBISLINK_WITH_CONSOLE_ENV`.

## Rules

- A row is a **public, full chain**: a firmware range on which a documented
  chain gets from a stock console to running payloads. Vulnerability scopes,
  userland-only entry points, activators (HEN) and tools are not rows.
- `from` and `to` are both required and inclusive. No open ends: a range
  never claims firmware nobody documented.
- `names` are the chain's public names, shown as plain text. No links, no
  instructions, no personal names.
- `source` is one primary document (a README or changelog) pinned to a
  commit: `https://github.com/<owner>/<repo>/blob/<40-hex commit>/<file>`.
  `tests/test_compat_table.cpp` accepts only the owners of the projects
  that were read for this table. Release pages, mirrors, forks and
  community ports are not sources, and are not rows.
- Every row has the `date` it was checked. A firmware the table does not
  cover is "not in this app's table", never "no public jailbreak".
- `latest` (the newest firmware the platform holder publishes) is added only
  with a primary source for it. Without it the app's update warning uses
  its generic form.

## Schema 1

```json
{ "schema": 1, "platform": "ps4" | "ps5", "updated": "YYYY-MM-DD",
  "latest": { "firmware": "x.yz", "date": "YYYY-MM-DD", "source": "https://…" },
  "chains": [ { "from": "x.yz", "to": "x.yz", "names": ["…"],
                "date": "YYYY-MM-DD", "source": "https://github.com/…/blob/<commit>/…" } ] }
```

`latest` is optional. A file that does not parse fails the tests; at run
time the panel then says its data could not be read instead of guessing.

## Updating

Change a row only from a primary source read at a pinned commit, update its
`date` and the file's `updated`, and run the tests.
