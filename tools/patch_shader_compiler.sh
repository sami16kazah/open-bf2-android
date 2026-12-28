#!/usr/bin/env bash
# Applies the port's own vkd3d-shader patches to an output folder of engine/tools/linux/build-nativefx.py and rebuilds that
# library, once. Runs inside the build container: tools/patch_shader_compiler.sh <folder> <jobs>
set -euo pipefail
N="$1"; PATCH="$(cd "$(dirname "$0")/.." && pwd)/patches/vkd3d-minus-bool.patch"
if patch -p1 -d "$N/vkd3d-src" --forward --dry-run < "$PATCH" > /dev/null 2>&1; then
  patch -p1 -d "$N/vkd3d-src" --forward < "$PATCH"
elif ! patch -p1 -d "$N/vkd3d-src" --reverse --dry-run < "$PATCH" > /dev/null 2>&1; then
  echo "$PATCH does not fit $N/vkd3d-src" >&2; exit 1
fi
make -C "$N/vkd3d" -j"$2" libvkd3d-shader.la > "$N/logs/vkd3d-patched.log" 2>&1 || { tail -20 "$N/logs/vkd3d-patched.log"; exit 1; }
