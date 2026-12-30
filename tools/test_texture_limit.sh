#!/usr/bin/env bash
# Object textures get smaller as the phone's memory fills (gles/TextureLimit.h), on a PC. The second part puts some through
# the Direct3D 9 device and the OpenGL ES backend and reads the graphics memory back; it needs the PC build
# (tools/build_linux_gles.sh). Starts no game and shows no window.
set -euo pipefail
cd "$(dirname "$0")/.."
OUT="$(mktemp -d)"; trap 'rm -rf "$OUT"' EXIT
g++ -std=c++17 -O1 -Wall -Wextra -Werror gles/test/texture_limit.cpp -o "$OUT/test"
"$OUT/test"
tools/gles_test.sh small_textures
