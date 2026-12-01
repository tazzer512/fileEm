#!/usr/bin/env bash
# The macOS packages of the C++ app, from an installed bundle:
#   cmake --install build/macos-clang-release --component fileem --prefix "$PWD/build/dist"
#   FILEEM_DIST="$PWD/build/dist" packaging/macos/make-dmg.sh
# writes fileem-qt-<version>-macos-arm64.dmg (fileEm.app next to an Applications link, to drag it over) and
# fileem-qt-<version>-macos-arm64.zip into $FILEEM_OUT (default: build/). Prints the two paths.
set -euo pipefail

here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
cpp="$(cd "$here/../.." && pwd)"
dist="${FILEEM_DIST:-$cpp/build/dist}"
out="${FILEEM_OUT:-$cpp/build}"
app="$dist/fileEm.app"

if [[ ! -d "$app" ]]; then
    echo "No $app: install the fileem component first (see the top of this script)." >&2
    exit 1
fi
version="$(/usr/libexec/PlistBuddy -c 'Print :CFBundleShortVersionString' "$app/Contents/Info.plist")"
name="fileem-qt-$version-macos-$(uname -m)"
mkdir -p "$out"

stage="$(mktemp -d)"
trap 'rm -rf "$stage"' EXIT
ditto "$app" "$stage/fileEm.app"
ln -s /Applications "$stage/Applications"
rm -f "$out/$name.dmg" "$out/$name.zip"
hdiutil create -quiet -volname fileEm -srcfolder "$stage" -fs HFS+ -format UDZO "$out/$name.dmg"
ditto -c -k --keepParent "$app" "$out/$name.zip"
echo "$out/$name.dmg"
echo "$out/$name.zip"
