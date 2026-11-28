#!/usr/bin/env bash
# Builds the C++ app in release mode and puts it, with the Qt libraries and plugins it needs, in one folder that runs
# without an installed Qt: cpp/build/dist (bin/fileem, lib/, plugins/). install.sh and make-deb.sh package that folder.
#
#   cpp/packaging/linux/make-dist.sh
#
# FILEEM_DIST writes the folder elsewhere; FILEEM_PRESET picks another configure/build preset.
set -euo pipefail

here="$(cd "$(dirname "$0")" && pwd)"
cpp="$(cd "$here/../.." && pwd)"
preset="${FILEEM_PRESET:-linux-gcc-release}"
dist="$(realpath -m "${FILEEM_DIST:-$cpp/build/dist}")"  # Qt's deploy step wants an absolute path

cd "$cpp"
cmake --preset "$preset" >/dev/null
cmake --build --preset "$preset" --target fileem
rm -rf "$dist"
cmake --install "build/$preset" --component fileem --prefix "$dist" >/dev/null
echo "$dist"
