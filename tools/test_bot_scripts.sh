#!/usr/bin/env bash
# A mod whose bot settings are missing or incomplete gets Battlefield 2's (GameLogic.cpp), on a PC. Starts no game.
set -euo pipefail
cd "$(dirname "$0")/.."
OUT="$(mktemp -d)"; trap 'rm -rf "$OUT"' EXIT
sed -n '/^bool runBotScript(/,/^}/p;/^void runBotSettings(/,/^}/p' engine/Code/BF2/Game/GameLogic/GameLogic.cpp > "$OUT/bot_scripts.inl"
g++ -std=c++17 -Wall -Wextra -Werror -I"$OUT" gles/test/bot_scripts.cpp -o "$OUT/test"
"$OUT/test" 2>/dev/null
