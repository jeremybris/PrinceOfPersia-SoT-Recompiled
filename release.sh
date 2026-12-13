#!/bin/sh
# usage: ./release.sh [version]   e.g. ./release.sh v0.2.0  ->  POPSoT-v0.2.0-Linux-x64.tar.gz
# The archive is the portable folder: the program, recomplauncher.json (RecompLauncher's Easy Setup and settings),
# an empty assets folder, README.md and the third party notices. No game files, no settings file.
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
mkdir -p "$OUT/release/$NAME/assets"
cp "$OUT/$GAME_EXE" recomplauncher.json README.md "$SDK/THIRD_PARTY.txt" "$OUT/release/$NAME/"
# the debugging tables stay out of the archive: the program's own crash log needs none of them
strip --strip-debug "$OUT/release/$NAME/$GAME_EXE"
chmod 755 "$OUT/release/$NAME/$GAME_EXE"
tar -C "$OUT/release" -czf "$NAME.tar.gz" "$NAME"
echo "$NAME.tar.gz"
