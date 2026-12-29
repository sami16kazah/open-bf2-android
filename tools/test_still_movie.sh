#!/usr/bin/env bash
# A menu movie of one picture is decoded once (the engine's Video.cpp with a counting decoder), on a PC. Starts no game.
set -euo pipefail
cd "$(dirname "$0")/.."
ENGINE="$(command -v podman || command -v docker)"
"$ENGINE" run --rm --network=none -v "$PWD":/w:z,ro openbf2-linux-build bash -c '
  set -e
  B=/w/engine/Code/BF2
  g++ -std=gnu++17 -O1 -w -fpermissive -fms-extensions -DBF2_GFX_DXVK=1 -DBF2_GFX_GLES=1 -DBF2_IMAGE_RENDDX9 -DBF2_LINUX_CLIENT=1 -DBF2_STATIC_PLUGINS=1 -D_ITERATOR_DEBUG_LEVEL=0 \
      -DBF2_PLATFORM_POSIX -DDEDICATED=0 -D_LINUX -include $B/Core/BuildConfig.h -include $B/Core/PlatformCompat.h \
      -include $B/Platform/Gfx/MacSupport.h -I$B/Platform/Gfx/MacInclude -I$B/Platform/Gfx/Include -I$B \
      /w/gles/test/still_movie.cpp -o /tmp/test
  /tmp/test'
