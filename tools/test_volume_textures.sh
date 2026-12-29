#!/usr/bin/env bash
# Compressed 3D textures (mods' maps have them) through the Direct3D 9 device and the OpenGL ES backend, read back from
# graphics memory. Needs the PC build (tools/build_linux_gles.sh); starts no game and shows no window.
set -euo pipefail
cd "$(dirname "$0")/.."
ENGINE="$(command -v podman || command -v docker)"
"$ENGINE" run --rm -v "$PWD":/w:z -w /w/out/linux-gles openbf2-linux-build bash -c '
  set -e
  G=/w/engine/Code/BF2/Platform/Gfx FX=Code/Tests/linux_fx/effect N=/w/out/nativefx-gles
  mkdir -p /w/out/test-volume
  g++ -std=gnu++17 -O1 -w -DBF2_GFX_GLES=1 -DBF2_FX_NATIVE=1 -DBF2_IMAGE_RENDDX9=1 -DDEDICATED=0 \
      -include /w/engine/Code/BF2/Core/BuildConfig.h -I/w/engine/Code/BF2 -I$G/Metal -I$G/MacInclude -I$G/Include \
      /w/gles/test/volume_textures.cpp /w/gles/test/host.cpp -o /w/out/test-volume/test \
      gles/libbf2_gles_device.a Code/Tests/linux_d3dx/libbf2_dxvk_d3dx.a $FX/libbf2_dxvk_effect.a $FX/libbf2_fx_native_compiler.a \
      $FX/libbf2_fx_runtime.a $FX/libbf2_fx_native.a gles/libbf2_gles_device.a $N/vkd3d/.libs/libvkd3d-shader.a \
      $N/vkd3d/.libs/libvkd3d-common.a $N/mojo/libmojoshader.a -lGLESv2 -lcrypto -lSDL3 -ljpeg -lpng -lz -ldl -pthread'
SDL_VIDEODRIVER=offscreen out/test-volume/test
