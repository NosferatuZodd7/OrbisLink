#!/usr/bin/env bash
# SPDX-License-Identifier: AGPL-3.0-or-later
#
# CI only: installs what the Windows build needs on ubuntu-26.04, at the
# versions written here, from the job's cache when it has them.
#
#   scripts/ci-packages.sh mingw|wine FOLDER
#
# The package mirror sometimes slows down to 160 KB/s without ever going
# silent, which no apt timeout notices: each download has a limit in all, and
# the next one asks another mirror and goes on where it stopped.
set -euo pipefail

case "${1:-}" in
	mingw)
		# Only the 64-bit compilers (the builds are x86_64-w64-mingw32): half
		# of what mingw-w64 brings, which also has the 32-bit ones.
		packages=(gcc-mingw-w64-x86-64=13.2.0-6ubuntu1+26.1 g++-mingw-w64-x86-64=13.2.0-6ubuntu1+26.1
			nsis=3.10-2ubuntu2 cmake=4.2.3-2ubuntu2 ninja-build=1.13.2-1) ;;
	wine) packages=(wine64=10.0~repack-12ubuntu1) ;;
	*) echo "usage: $0 mingw|wine FOLDER" >&2; exit 2 ;;
esac
folder="$(mkdir -p "$2" && cd "$2" && pwd)"
mirrors="${ORBISLINK_APT_MIRRORS:-/etc/apt/apt-mirrors.txt}"
limit="${ORBISLINK_APT_LIMIT:-120}"

# The runner's home is closed to apt's own user, so apt reads and writes as root.
as_root="APT::Sandbox::User=root"

# From the folder alone. The proxy that is not there keeps apt off the network
# when something is missing: its --no-download refuses local files too.
install_downloaded() {
	compgen -G "$folder/*.deb" >/dev/null && sudo apt-get install -y -o "$as_root" -o Acquire::Retries=0 \
		-o Acquire::http::Proxy=http://127.0.0.1:9 -o Acquire::https::Proxy=http://127.0.0.1:9 "$folder"/*.deb
}

if install_downloaded; then
	echo "Installed from the cache."
	exit 0
fi
# None, or they no longer fit this runner: never two versions side by side.
rm -f "$folder"/*.deb

for attempt in 1 2 3; do
	if [ "$attempt" -eq 2 ] && [ -f "$mirrors" ]; then
		echo "::warning::The package mirror was too slow or failed; asking Ubuntu's own."
		sudo sed -i '/azure/d' "$mirrors"
	fi
	if sudo timeout -k 10 "$limit" apt-get update \
		&& sudo timeout -k 10 "$limit" apt-get install -y --download-only \
			-o "$as_root" -o "Dir::Cache::archives=$folder" "${packages[@]}"; then
		install_downloaded
		# apt's own subfolder is not readable by the step that saves the cache.
		sudo rm -rf "$folder/partial" "$folder/lock"
		exit 0
	fi
done
echo "::error::The packages could not be downloaded in $attempt attempts." >&2
exit 1
