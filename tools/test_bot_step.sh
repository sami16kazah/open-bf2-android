#!/usr/bin/env bash
# A bot step that its vehicle type does not allow: the engine's own functions, on a PC. Starts no game.
#   tools/test_bot_step.sh [BAPInterpreter.cpp to test instead]
set -euo pipefail
cd "$(dirname "$0")/.."
OUT="$(mktemp -d)"; trap 'rm -rf "$OUT"' EXIT
A=engine/Code/BF2/AI/AIDLL/AI
{ sed -n '/^void reportRefusedStep(/,/^}/p;/^bool BAPInterpreter::execute(/,/^}/p' "${1:-$A/AIPlanInterpreter/BAPInterpreter.cpp}" | sed 's/std::fprintf(/printf_to_log(/'
  sed -n '/^bool BAPCombinerSerial::execute(/,/^}/p' $A/AIBotActionPlan/BAPCombinerSerial.cpp
  sed -n '/^bool BAPCombinerParallel::execute(/,/^}/p' $A/AIBotActionPlan/BAPCombinerParallel.cpp
  echo 'void BotMain::step() { bool ok = true, failed = false;'
  sed -n '/^        m_planInterpreter->execute(m_activePlan, this, ok, failed);/p;/^        m_planInvalid = failed || !ok;/p' $A/AIBot/BotMain.cpp
  echo '}'; } > "$OUT/bot_step.inl"
g++ -std=c++17 -O1 -g -Wall -Wextra -Wno-unused-function -fsanitize=undefined -fsanitize-trap=undefined -D_GLIBCXX_ASSERTIONS -I"$OUT" gles/test/bot_step.cpp -o "$OUT/test"
"$OUT/test"
