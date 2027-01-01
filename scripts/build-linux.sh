#!/usr/bin/env bash
# SPDX-License-Identifier: AGPL-3.0-or-later
#
# Builds, tests and packages the Linux x86-64 version.
#   sudo apt install cmake ninja-build libcurl4-openssl-dev
#   ./scripts/build-linux.sh
set -euo pipefail

REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
VERSION="${ORBISLINK_VERSION:-0.1.0}"
VERSION="${VERSION#v}"
# CMake gets a release by its tag ("v1.2.3"), which is how it refuses the
# testing-only options in a stable one; with no version given, a local build.
VERSION_NAME="${ORBISLINK_VERSION:+v}$VERSION"
BUILD="${ORBISLINK_BUILD_DIR:-$REPO/build-release}"
DIST="$REPO/dist"
STAGE="$DIST/orbislink-$VERSION-linux-x86_64"

GENERATOR=(-G "Unix Makefiles")
if command -v ninja >/dev/null; then GENERATOR=(-G Ninja); fi

# The version has to be passed: without this the Linux package always came
# out with the CMakeLists default version, whatever the tag.
cmake -S "$REPO" -B "$BUILD" "${GENERATOR[@]}" -DCMAKE_BUILD_TYPE=Release \
	-DORBISLINK_VERSION_NAME="$VERSION_NAME" \
	-DORBISLINK_REPOSITORY="${ORBISLINK_REPOSITORY:-}" \
	-DORBISLINK_WITH_TRANSFER="${ORBISLINK_WITH_TRANSFER:-OFF}" \
	-DORBISLINK_WITH_NOVA="${ORBISLINK_WITH_NOVA:-OFF}" \
	-DORBISLINK_WITH_CONSOLE_ENV="${ORBISLINK_WITH_CONSOLE_ENV:-OFF}" \
	-DORBISLINK_WITH_SHADOWMOUNT="${ORBISLINK_WITH_SHADOWMOUNT:-OFF}" \
	-DORBISLINK_WITH_PAYLOAD_FETCH="${ORBISLINK_WITH_PAYLOAD_FETCH:-OFF}"
cmake --build "$BUILD"
ctest --test-dir "$BUILD" --output-on-failure

rm -rf "$STAGE"
mkdir -p "$STAGE"
cp "$BUILD/orbislink-cli" "$STAGE/"
strip "$STAGE/orbislink-cli" 2>/dev/null || true
cp "$REPO/LICENSE" "$STAGE/"
cp "$REPO/third-party/figtree/LICENSE.txt" "$STAGE/LICENSE-Figtree.txt"
cp "$REPO/third-party/jetbrains-mono/LICENSE.txt" "$STAGE/LICENSE-JetBrainsMono.txt"
for name in BarlowCondensed EBGaramond ShareTechMono ShipporiMinchoB1; do
	cp "$REPO/third-party/theme-fonts/OFL-$name.txt" "$STAGE/LICENSE-$name.txt"
done
cp "$REPO/third-party/lucide/LICENSE" "$STAGE/LICENSE-Lucide.txt"
cp "$REPO/third-party/liborbispkg/LICENSE" "$STAGE/LICENSE-LibOrbisPkg.txt"
cp "$REPO/README.md" "$STAGE/"
mkdir -p "$STAGE/mock-console"
cp "$REPO"/tools/mock-console/*.py "$STAGE/mock-console/"

tar -czf "$DIST/orbislink-$VERSION-linux-x86_64.tar.gz" -C "$DIST" \
	"orbislink-$VERSION-linux-x86_64"
echo "dist/orbislink-$VERSION-linux-x86_64.tar.gz"
