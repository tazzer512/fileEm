#!/usr/bin/env bash
# Installs the C++ build of fileEm for the current user (no root needed): copies the self-contained folder of
# make-dist.sh to ~/.local/share/fileem-cpp, adds the icons and the launcher entry, so fileEm shows up in the app grid /
# menu and the dock shows its icon. Next to the Java app's install (tools/install-linux.sh), not over it. The Rust app
# uses the same app id, so its launcher entry and icons are replaced by these (and the other way round).
#
#   cpp/packaging/linux/make-dist.sh && cpp/packaging/linux/install.sh
#   cpp/packaging/linux/install.sh --uninstall
#
# FILEEM_DIST installs another folder (tests); XDG_DATA_HOME moves the whole install. Settings in ~/.config/fileem stay.
set -euo pipefail

here="$(cd "$(dirname "$0")" && pwd)"
cpp="$(cd "$here/../.." && pwd)"
repo="$(cd "$cpp/.." && pwd)"
data="${XDG_DATA_HOME:-$HOME/.local/share}"
app_dir="$data/fileem-cpp"
# The entry is named after the app id the windows carry (app_info::app_id, QGuiApplication::desktopFileName): Wayland's
# app id and X11's window class. That links running windows to this entry and its icon.
app_id="com.fileem.FileEm"
desktop="$data/applications/$app_id.desktop"
icons="$data/icons/hicolor"

refresh() {
    command -v update-desktop-database >/dev/null && update-desktop-database -q "$data/applications" || true
    command -v gtk-update-icon-cache >/dev/null && gtk-update-icon-cache -q -t "$icons" || true
}

if [[ "${1:-}" == "--uninstall" ]]; then
    rm -rf "$app_dir"
    rm -f "$desktop"
    find "$icons" -path "*/apps/$app_id.png" -delete 2>/dev/null || true
    refresh
    echo "fileEm (Qt) uninstalled (settings in ~/.config/fileem are kept)."
    exit 0
fi

dist="${FILEEM_DIST:-$cpp/build/dist}"
if [[ ! -x "$dist/bin/fileem" ]]; then
    echo "No app folder found at $dist" >&2
    echo "Build it first: cpp/packaging/linux/make-dist.sh" >&2
    exit 1
fi

mkdir -p "$data"
rm -rf "$app_dir.new"
cp -a "$dist" "$app_dir.new"
rm -rf "$app_dir"
mv "$app_dir.new" "$app_dir"

for size in 16 24 32 48 64 128 256 512; do
    mkdir -p "$icons/${size}x${size}/apps"
    cp "$repo/src/main/resources/com/fileem/icons/fileem-$size.png" "$icons/${size}x${size}/apps/$app_id.png"
done

mkdir -p "$data/applications"
sed "s|^Exec=fileem |Exec=\"$app_dir/bin/fileem\" |" "$here/$app_id.desktop" > "$desktop.new"
mv -f "$desktop.new" "$desktop"

refresh
echo "fileEm (Qt) installed: $app_dir/bin/fileem"
echo "Start it from the app grid / menu (search \"fileEm\"), or run: $app_dir/bin/fileem"
