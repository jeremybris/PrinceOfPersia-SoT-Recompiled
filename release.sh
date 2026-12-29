#!/bin/sh
# usage: ./release.sh [version]   e.g. ./release.sh v0.6.0  ->  POPSoT-v0.6.0-Linux-x64.tar.gz
# The archive is the portable folder's contents, laid out as the Windows zip is: the program, recomplauncher.json
# (RecompLauncher's Easy Setup and settings), an empty assets folder, the mods folder, README.md, the third party notices and, when it
# is beside this script or the program, shaders.seed (shaders compiled at the first start). No game files, no settings.
set -e
cd "$(dirname "$0")"
GAME_EXE=POPSoT
VERSION="${1:-dev}"
OUT=out/build/linux
NAME="$GAME_EXE-$VERSION-Linux-x64"
[ -x "$OUT/$GAME_EXE" ] || ./build.sh
[ -f recomplauncher.json ] || { echo "recomplauncher.json is missing: every release ships it."; exit 1; }
SDK="$(cat "$OUT/sdk_dir.txt")"
rm -rf "$OUT/release" "$NAME.tar.gz"
mkdir -p "$OUT/release/assets"
cp "$OUT/$GAME_EXE" recomplauncher.json README.md LICENSE "$SDK/THIRD_PARTY.txt" "$OUT/release/"
cp -r mods "$OUT/release/"  # for the menu's Mods page
for seed in seed/shaders.seed shaders.seed "$OUT/shaders.seed"; do
    [ -f "$seed" ] && cp "$seed" "$OUT/release/" && break
done
# the debugging tables stay out of the archive: the program's own crash log needs none of them
strip --strip-debug "$OUT/release/$GAME_EXE"
chmod 755 "$OUT/release/$GAME_EXE"
tar -C "$OUT/release" -czf "$NAME.tar.gz" .
echo "$NAME.tar.gz"
