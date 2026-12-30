#!/usr/bin/env bash
# A new squad while all nine are taken, and a map whose water stands still: the engine's own functions, on a PC. Starts no game.
set -euo pipefail
cd "$(dirname "$0")/.."
OUT="$(mktemp -d)"; trap 'rm -rf "$OUT"' EXIT
M=engine/Code/BF2/Menu G=engine/Code/BF2/Geom
{ sed -n '/^const std::string defaultSquadNames\[27\] = {/,/^};/p;/^void HudSquad::finishSquadCreate()/,/^}/p;/^std::string HudSquad::getAvailableSquadName(/,/^}/p' $M/HudSquad.cpp
  sed -n '/^int BF2HudManager::findEmptySquad(/,/^}/p;/^void BF2HudManager::createSquad(/,/^}/p' $M/BF2HudManager.cpp; } > "$OUT/squads.inl"
sed -n '/^    void keepInCycle()/,/^    }/p' $G/Terrain.h > "$OUT/water_phase.inl"
sed -n '/^dx9rend::EngineTexture\* TerrainWaterFrameList::currentFrame()/,/^}/p;/^dx9rend::EngineTexture\* TerrainWaterFrameList::nextFrame()/,/^}/p;/^float TerrainWaterFrameList::frameBlend()/,/^}/p' $G/Terrain.cpp > "$OUT/water.inl"
g++ -std=c++17 -O1 -g -Wall -Wextra -I"$OUT" gles/test/squad_water.cpp -o "$OUT/test"
"$OUT/test"
