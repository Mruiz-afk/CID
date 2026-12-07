#!/bin/bash
# Builds dist/CID-<version>.flatpak (package installable with "flatpak install").
# Requires: flatpak, org.flatpak.Builder and, from Flathub, org.kde.Sdk//6.11 and
# org.kde.Platform//6.11. Also wireproxy (build/wireproxy, $WIREPROXY or on the PATH).
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../.." && pwd)
id=io.github.Mruiz_afk.CID
version=$(sed -n 's/^project(CID VERSION \([0-9.]*\).*/\1/p' "$root/CMakeLists.txt")
work=${FLATPAK_WORK:-$root/dist/flatpak}

wireproxy=${WIREPROXY:-}
[ -z "$wireproxy" ] && [ -x "$root/build/wireproxy" ] && wireproxy=$root/build/wireproxy
[ -z "$wireproxy" ] && wireproxy=$(command -v wireproxy || true)
[ -n "$wireproxy" ] || { echo "wireproxy is missing" >&2; exit 1; }
mkdir -p "$here/wireproxy"
install -m 755 "$wireproxy" "$here/wireproxy/wireproxy"

if [ -n "${FLATPAK_BUILDER:-}" ]; then builder=("$FLATPAK_BUILDER")
elif command -v flatpak-builder >/dev/null; then builder=(flatpak-builder)
else builder=(flatpak run --command=flatpak-builder org.flatpak.Builder); fi
"${builder[@]}" --force-clean --disable-rofiles-fuse --state-dir="$work/state" --repo="$work/repo" \
    "$work/build" "$here/$id.yml"
flatpak build-bundle --runtime-repo=https://dl.flathub.org/repo/flathub.flatpakrepo \
    "$work/repo" "$root/dist/CID-$version.flatpak" "$id"
rm -rf "$here/wireproxy"
ls -la "$root/dist/CID-$version.flatpak"
