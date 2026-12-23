#!/usr/bin/env bash
# SPDX-License-Identifier: AGPL-3.0-or-later
#
# scripts/ci-packages.sh with an apt that only pretends: a mirror that never
# ends is left for another one, the cache needs no network, and a cache that
# no longer fits is thrown away.
set -euo pipefail

script="$1"
work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT
mkdir "$work/bin"
printf '#!/bin/sh\nexec "$@"\n' > "$work/bin/sudo"
cat > "$work/bin/apt-get" <<'APT'
#!/usr/bin/env bash
echo "$*" >> "$WORK/calls"
case "$*" in
	update) ;;
	*--download-only*)
		if grep -q azure "$WORK/mirrors" || [ -e "$WORK/all-slow" ]; then sleep 30; fi
		touch "$WORK/cache/good.deb" ;;
	*--no-download*) exit 100 ;; # as apt does with files of its own folder
	*127.0.0.1*.deb) [ ! -e "$WORK/cache/old.deb" ] ;;
	*) exit 100 ;;
esac
APT
chmod +x "$work"/bin/*
export WORK="$work" PATH="$work/bin:$PATH" ORBISLINK_APT_LIMIT=1 ORBISLINK_APT_MIRRORS="$work/mirrors"

check() { "${@:2}" || { echo "FAILED: $1" >&2; cat "$work/calls" >&2; exit 1; }; }
fresh() { rm -rf "$work/cache" "$work/calls" "$work/all-slow"; printf 'http://azure.example/\nhttp://ubuntu.example/\n' > "$work/mirrors"; }
run() { "$script" mingw "$work/cache" >/dev/null 2>&1; }
downloads() { grep -c -- --download-only "$work/calls" || true; }

fresh
check "a slow mirror is left for the next one" run
check "exactly one more try" test "$(downloads)" = 2
check "the versions are fixed" grep -q 'nsis=[0-9]' "$work/calls"

rm "$work/calls"
check "the cache is enough" run
check "no network with the cache" test "$(wc -l < "$work/calls")" = 1

fresh; mkdir "$work/cache"; touch "$work/cache/old.deb"
check "a cache that does not fit is replaced" run
check "nothing old stays" test ! -e "$work/cache/old.deb"

fresh; touch "$work/all-slow"
if run; then echo "FAILED: every mirror slow must fail the step" >&2; exit 1; fi
check "three tries, no more" test "$(downloads)" = 3
echo "All checks passed."
