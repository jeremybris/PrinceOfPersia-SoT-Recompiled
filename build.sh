#!/bin/sh
# Linux build: ./build.sh  ->  out/build/linux/POPSoT
# Needs clang, lld, cmake (3.25 or newer), ninja, git, python3 and the development packages SDL builds against.
# On Ubuntu or Debian:
#   sudo apt install clang lld cmake ninja-build git python3 pkg-config libx11-dev libxext-dev libxrandr-dev \
#     libxcursor-dev libxi-dev libxfixes-dev libxss-dev libxkbcommon-dev libwayland-dev wayland-protocols libegl-dev \
#     libdrm-dev libgbm-dev libasound2-dev libpulse-dev libpipewire-0.3-dev libdbus-1-dev libudev-dev libdecor-0-dev
set -e
cd "$(dirname "$0")"
GAME_XBE=default.xbe
GAME_EXE=POPSoT
if [ ! -f "assets/$GAME_XBE" ]; then
    echo "Put the full game files in the assets folder first: $PWD/assets"
    echo "It needs $GAME_XBE with the game's folders beside it."
    exit 1
fi
missing=
for t in clang++ ld.lld cmake ninja git python3; do
    command -v "$t" > /dev/null 2>&1 || missing="$missing $t"
done
if [ -n "$missing" ]; then
    echo "missing:$missing"
    echo "Install them (the package list is at the top of this file), then run this again."
    exit 1
fi
echo "[1/2] Configure"
cmake --preset linux > /dev/null
echo "[2/2] Game code"
echo "      the first build recompiles $GAME_XBE, expect 30 to 90 minutes ..."
cmake --build out/build/linux
echo
echo "Built: out/build/linux/$GAME_EXE"
echo "Play:  out/build/linux/$GAME_EXE --game assets"
