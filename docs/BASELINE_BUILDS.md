# Baseline builds

What builds and passes on a clean Linux machine, recorded before and after
the provider-layer / A2 / A5 / logo change set. Run in a disposable Linux
container (4 shared cores, builds limited to `-j2`); no real console.

## Base

| | |
|---|---|
| Commit | `0877ee6` (`origin/beta`, version 1.4.4-dev.148) |
| OS | Ubuntu 24.04.5 LTS (x86_64) |
| Compiler | GCC 13.3.0 |
| CMake / Ninja | 3.28.3 / 1.11.1 |
| Qt | 6.4.2 (Ubuntu packages) |
| Python | 3.13 |
| Dependencies | exactly the apt packages of `.github/workflows/ci.yml` (Linux and Linux GUI jobs), plus `qt6-tools-dev qt6-tools-dev-tools qt6-l10n-tools` (lupdate/lrelease), `python3-pil` and `python3-yaml` |
| Submodules | `git submodule update --init --recursive --depth 1` (chiaki-ng pointer unchanged) |

## Commands (as CI)

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo \
      -DORBISLINK_WARNINGS_AS_ERRORS=ON -DORBISLINK_ENABLE_STREAM=ON
cmake --build build -j2
test -f build/liborbislink_stream.a
ctest --test-dir build --output-on-failure
python3 scripts/check-qml.py
python3 scripts/check-win32-names.py
python3 scripts/check-workflows.py
./scripts/screenshots.sh <scratch folder>   # GUI smoke test, Xvfb
./scripts/gui-selftest.sh                   # drag and drop self-check, Xvfb
```

The single configuration above builds the core, the CLI, Remote Play
(`orbislink_stream`) and the Qt GUI (`orbislink-gui`) together.

## Results

| Step | Before (0877ee6) | After (working tree) |
|---|---|---|
| Configure (Qt 6.4.2 found, SDL2 found) | pass | pass |
| Build, warnings as errors, stream on, GUI included | pass (about 4 min at -j2) | pass |
| Remote Play library built | pass | pass |
| `ctest` | 45/45 pass | 47/47 pass (new: `test_hen_provider`, `test_display_block`; extended: `test_rpi_protocol`, `integration_mock_console`) |
| `check-qml.py` | pass | pass |
| `check-win32-names.py` | pass (266 files) | pass (269 files) |
| `check-workflows.py` | pass | pass |
| `screenshots.sh` (GUI smoke test) | pass, 19 screenshots | pass, 19 screenshots |
| `gui-selftest.sh` | pass | pass |
| lupdate / lrelease | — | 2888 texts, 0 unfinished in pt-PT and en |

Nothing failed or was blocked. Environmental notes: `screenshots.sh` tries to
fetch homebrew icons from public sites; the container's network proxy refused
those hosts and the script went on without the icons, as it is written to do
(not a failure). The Windows jobs (MSVC, vcpkg, NSIS) were not run: they need
a Windows runner.

## Not covered here

No real PS4 or PS5 was used. Everything console-facing was checked against
the fake console (`tools/mock-console/mock_console.py`) and the unit tests'
fake servers only.
