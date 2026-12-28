#!/usr/bin/env bash
# Tests of the crash logs on a PC: the inbox (server/crash-logs), the app's cleaning and sending (CrashLog.java is
# plain Java), and tools/crash_logs.py reading back what arrived. Nothing leaves this PC.
#   tools/test_crash_log.sh [openbf2.log ...]      real logs to send through it too
set -euo pipefail
LOGS=(); for f in "$@"; do LOGS+=("$(realpath "$f")"); done
cd "$(dirname "$0")/.."
P=io/github/sami16kazah/openbf2
OUT="$(mktemp -d)"
# the inbox's list of errors needs Node's SQLite (Node 22.13 or later): nvm's newest goes first
NEW="$(ls -d "$HOME"/.nvm/versions/node/v*/bin 2>/dev/null | sort -V | tail -1)"; export PATH="${NEW:+$NEW:}$PATH" NODE_NO_WARNINGS=1
node server/crash-logs/test.mjs | grep -v "^ok"
mkdir "$OUT/classes" "$OUT/inbox"
java -m jdk.compiler/com.sun.tools.javac.Main -encoding UTF-8 -source 8 -target 8 -Xlint:-options -d "$OUT/classes" \
    "android/app/src/main/java/$P/CrashLog.java" "android/app/src/test/java/$P/CrashLogTest.java"
node server/crash-logs/test.mjs serve "$OUT/inbox" & SERVER=$!
trap 'kill $SERVER; rm -rf "$OUT"' EXIT
for _ in $(seq 50); do [ -s "$OUT/inbox/port" ] && break; sleep 0.1; done
java -cp "$OUT/classes" io.github.sami16kazah.openbf2.CrashLogTest "http://127.0.0.1:$(cat "$OUT/inbox/port")" ${LOGS[@]+"${LOGS[@]}"}
CRASH_LOGS_FROM="$OUT/inbox" CRASH_LOGS_TO="$OUT/read" python3 tools/crash_logs.py
