# ShadowMountPlus fixtures

Made-up answers of ShadowMountPlus's HTTP API, one file per route, for
`tests/test_shadowmount.cpp`. Every value is fake (`"fake_data": true`):
the console is `192.0.2.10`, the games are "Jogo de Exemplo" with ids
`PPSA00000`, `PPSA00001` and `CUSA00000`.

- `1.7/`: the shapes of its API at branch `1.7` (commit `9655b9d8c757`),
  checked against its published `docs/openapi.yaml` at that commit.
- `1.7beta1/`: the routes whose answers differ at tag `1.7beta1` (commit
  `4102fa7aa549`): no per-game `can_*` flags, no `destinations`, no
  `error_reason`.
- `config/`: settings files written for these tests. The SMB password in
  them is a canary that must never come out of the app.

Format: `{route, method, request: {body}, responses: [{name, http_status,
headers, body}]}`. `tests/fake_http_server.h` serves a folder of them
(`serveRoutes`), the first response of each route unless `prefer()` picks
another by `<route>#<name>`.

Only the request and answer shapes were used, by protocol: no code of
ShadowMountPlus is in this repository.
