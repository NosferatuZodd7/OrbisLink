#!/usr/bin/env bash
# SPDX-License-Identifier: AGPL-3.0-or-later
#
# CI only: installs what the Windows build needs on ubuntu-26.04, at the
# versions written here, from the job's cache when it has them.
#
#   scripts/ci-packages.sh mingw|wine FOLDER
#
# The package mirror sometimes slows down to 160 KB/s without ever going
# silent, which no apt timeout notices: each attempt has a limit in all, and
# the next one asks another mirror and goes on where it stopped.
set -euo pipefail

case "${1:-}" in
	mingw)
		# Only the 64-bit compilers (the builds are x86_64-w64-mingw32): half
		# of what mingw-w64 brings, which also has the 32-bit ones. Everything
		# they bring is named: the compiler itself is a dependency, and an
		# update of it would come in by itself. CMake and Ninja are the image's.
		gcc=13.2.0-6ubuntu1+26.1 binutils=2.45.90.20260125-1ubuntu1+13.3 runtime=13.0.0-2ubuntu1 nsis=3.10-2ubuntu2
		packages=("binutils-mingw-w64-base=$binutils" "binutils-mingw-w64-x86-64=$binutils"
			"mingw-w64-common=$runtime" "mingw-w64-x86-64-dev=$runtime"
			"gcc-mingw-w64-base=$gcc" "gcc-mingw-w64-x86-64=$gcc"
			"gcc-mingw-w64-x86-64-posix=$gcc" "gcc-mingw-w64-x86-64-posix-runtime=$gcc"
			"gcc-mingw-w64-x86-64-win32=$gcc" "gcc-mingw-w64-x86-64-win32-runtime=$gcc"
			"g++-mingw-w64-x86-64=$gcc" "g++-mingw-w64-x86-64-posix=$gcc" "g++-mingw-w64-x86-64-win32=$gcc"
			"nsis=$nsis" "nsis-common=$nsis") ;;
	wine)
		# Its own four; the libraries it needs are the ones of the day.
		wine=10.0~repack-12ubuntu1
		packages=("wine64=$wine" "wine=$wine" "wine-common=$wine" "libwine=$wine") ;;
	*) echo "usage: $0 mingw|wine FOLDER" >&2; exit 2 ;;
esac
folder="$(mkdir -p "$2" && cd "$2" && pwd)"
mirrors="${ORBISLINK_APT_MIRRORS:-/etc/apt/apt-mirrors.txt}"
limit="${ORBISLINK_APT_LIMIT:-90}" # three attempts of two commands: under 10 minutes

# The folder is apt's own cache: what it has is not fetched again. The runner's
# home is closed to apt's user, so apt reads and writes there as root.
install=(apt-get install -y -o APT::Sandbox::User=root -o "Dir::Cache::archives=$folder")

# apt looks only at the size of a package it already has. These build the
# published program: a file whose SHA-256 is not the one in Ubuntu's signed
# lists is deleted, and fetched again.
drop_altered() {
	"${install[@]}" -qq --print-uris -o Acquire::ForceHash=SHA256 -o Dir::Cache::archives=/dev/null "${packages[@]}" |
		while read -r _ name _ hash; do
			if [ -e "$folder/$name" ] && ! echo "${hash#SHA256:}  $folder/$name" | sha256sum -c --status; then
				echo "::warning::$name in the cache is not Ubuntu's package: deleted."
				sudo rm -rf "${folder:?}/$name"
			fi
		done
}

# The packages whose version is not in the lists, each with what the lists have.
missing() {
	local package offered
	for package in "${packages[@]}"; do
		offered="$(apt-cache madison "${package%%=*}" | awk '{ print $3 }' | sort -u)"
		grep -Fxq -- "${package#*=}" <<< "$offered" || echo "$package (now: ${offered:-none})" | paste -sd ' '
	done
}

finish() {
	# apt's own files are not readable by the step that saves the cache.
	sudo rm -rf "$folder/partial" "$folder/lock"
	echo "$1"
	exit 0
}

if drop_altered && sudo "${install[@]}" --no-download "${packages[@]}"; then
	finish "Installed from the cache."
fi

for attempt in 1 2 3; do
	if [ "$attempt" -gt 1 ] && [ -f "$mirrors" ]; then
		echo "::warning::The package mirror was too slow or failed; asking the next one."
		sudo sed -i '1{$!d}' "$mirrors" # the last one stays
	fi
	sudo timeout -k 10 "$limit" apt-get update || continue
	if [ -n "$(missing)" ]; then
		# apt goes on with old lists, or with none, when a mirror fails: only
		# with every list fetched is it certain, and then no mirror has it.
		sudo timeout -k 10 "$limit" apt-get update -o APT::Update::Error-Mode=any || continue
		gone="$(missing)"
		if [ -n "$gone" ]; then
			echo "::error::Ubuntu no longer has these versions, so update scripts/ci-packages.sh: ${gone//$'\n'/, }" >&2
			exit 1
		fi
	fi
	if drop_altered \
		&& sudo timeout -k 10 "$limit" "${install[@]}" --download-only "${packages[@]}"; then
		sudo "${install[@]}" --no-download "${packages[@]}"
		finish "Installed after asking the mirror."
	fi
done
echo "::error::The mirrors failed or were too slow: the packages could not be downloaded in $attempt attempts." >&2
exit 1
