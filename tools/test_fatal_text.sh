#!/usr/bin/env bash
# The line a fatal engine message leaves at the log's end (android/jni/FatalText.h), on a PC.
set -euo pipefail
cd "$(dirname "$0")/.."
OUT="$(mktemp -d)"; trap 'rm -rf "$OUT"' EXIT
cat > "$OUT/test.cpp" <<'C'
#include "FatalText.h"
#include <cstdio>
static int failed;
static void same(const char* what, const std::string& got, const std::string& want)
{
    if (got != want) ++failed;
    std::printf("%s%s\n", got == want ? "ok      " : "FAILED  ", what);
    if (got != want) std::printf("        got  %s\n        want %s\n", got.c_str(), want.c_str());
}
int main()
{
    const std::string head = "Debug assertion failed!\n\nVersion: 1.5.3153-802.0 Build date:x\nModule: GameLogic\n";
    same("a message", bf2FatalLine(head + "File: Game/GameLogic/GameLogic.cpp\nLine: 1147\n\nText: Unable to find GamePlayObjects.con\n\nCurrent confile:\n"),
         "Unable to find GamePlayObjects.con (GameLogic.cpp:1147)");
    same("a Windows path", bf2FatalLine(head + "File: C:\\dice\\RendDX9\\TextureManager.cpp\nLine: 535\n\nText:  Failed. HRESULT 0x8876086C\n\n"),
         "Failed. HRESULT 0x8876086C (TextureManager.cpp:535)");
    same("only an expression", bf2FatalLine(head + "File: a.cpp\nLine: 7\n\nExpression: p != 0\n\n"), "p != 0 (a.cpp:7)");
    same("many lines: the first", bf2FatalLine(head + "File: p.cpp\nLine: 281\n\nText: init failed: Traceback\nstderr: x\n"), "init failed: Traceback (p.cpp:281)");
    same("another form", bf2FatalLine("out of memory"), "out of memory");
    same("nothing", bf2FatalLine(""), "");
    same("a long one", bf2FatalLine("\nText: " + std::string(5000, 'x') + "\n"), std::string(300, 'x'));
    return failed ? 1 : 0;
}
C
g++ -std=c++17 -Wall -Wextra -Werror -Iandroid/jni "$OUT/test.cpp" -o "$OUT/test"
"$OUT/test"
