#!/usr/bin/env bash
# Builds a .deb of the C++ app from the folder of make-dist.sh: the app with its Qt in /opt/fileem-qt, /usr/bin/fileem-qt,
# the launcher entry and the icons. Written to cpp/build/fileem-qt_<version>_<arch>.deb. It conflicts with the Rust
# app's package, which installs a launcher entry and icons of the same app id.
#
#   cpp/packaging/linux/make-dist.sh && cpp/packaging/linux/make-deb.sh
#
# FILEEM_DIST packages another folder and FILEEM_OUT writes elsewhere (tests).
set -euo pipefail

here="$(cd "$(dirname "$0")" && pwd)"
cpp="$(cd "$here/../.." && pwd)"
repo="$(cd "$cpp/.." && pwd)"
app_id="com.fileem.FileEm"
dist="${FILEEM_DIST:-$cpp/build/dist}"
out_dir="${FILEEM_OUT:-$cpp/build}"
if [[ ! -x "$dist/bin/fileem" ]]; then
    echo "No app folder found at $dist" >&2
    echo "Build it first: cpp/packaging/linux/make-dist.sh" >&2
    exit 1
fi
command -v dpkg-deb >/dev/null || { echo "dpkg-deb is missing" >&2; exit 1; }

# one version number: the pom's app.version (cmake/Version.cmake reads the same)
version="$(sed -n 's|.*<app.version>\(.*\)</app.version>.*|\1|p' "$repo/pom.xml" | head -1)"
arch="$(dpkg --print-architecture 2>/dev/null || echo amd64)"

root="$(mktemp -d)"
trap 'rm -rf "$root"' EXIT
mkdir -p "$root/opt" "$root/usr/bin"
cp -a "$dist" "$root/opt/fileem-qt"
chmod -R u+rwX,go+rX,go-w "$root/opt/fileem-qt"
ln -s /opt/fileem-qt/bin/fileem "$root/usr/bin/fileem-qt"
mkdir -p "$root/usr/share/applications"
sed "s|^Exec=fileem |Exec=/opt/fileem-qt/bin/fileem |" "$here/$app_id.desktop" > "$root/usr/share/applications/$app_id.desktop"
chmod 644 "$root/usr/share/applications/$app_id.desktop"
for size in 16 24 32 48 64 128 256 512; do
    install -Dm644 "$repo/src/main/resources/com/fileem/icons/fileem-$size.png" \
        "$root/usr/share/icons/hicolor/${size}x${size}/apps/$app_id.png"
done
# directories 755 whatever the umask (dpkg keeps them as they are)
find "$root" -type d -exec chmod 755 {} +
mkdir -p "$root/DEBIAN"
cat > "$root/DEBIAN/control" <<CONTROL
Package: fileem-qt
Version: $version
Architecture: $arch
Maintainer: fileEm <noreply@fileem.invalid>
Section: utils
Priority: optional
Depends: libc6, libstdc++6, libfontconfig1, libfreetype6, libxkbcommon0, libxkbcommon-x11-0, libegl1, libgl1, libdbus-1-3, libglib2.0-0
Recommends: udisks2, libglib2.0-bin, xdg-utils, libwayland-client0, libxcb-cursor0
Conflicts: fileem
Description: Explorer-style file manager with an optional second side (Qt)
 A file manager with a folder tree, tabs, eight views with thumbnails,
 a preview, search and bookmarks, and a Commander-style second side.
 This is the C++/Qt build; it brings its own Qt.
CONTROL

mkdir -p "$out_dir"
out="$out_dir/fileem-qt_${version}_${arch}.deb"
dpkg-deb --root-owner-group --build "$root" "$out" >/dev/null
echo "$out"
