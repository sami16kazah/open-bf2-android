#!/usr/bin/env bash
# Compressed 3D textures (mods' maps have them) through the Direct3D 9 device and the OpenGL ES backend, read back from
# graphics memory. Needs the PC build (tools/build_linux_gles.sh); starts no game and shows no window.
exec "$(dirname "$0")/gles_test.sh" volume_textures
