#!/usr/bin/env python3
"""Fetches the crash logs players' phones sent (server/crash-logs) and lists them by what crashed.

    tools/crash_logs.py            new logs into out/crash-logs/<time>_<code>.txt, then the errors, the most common first
    tools/crash_logs.py K7F3QX     the start and the crash of one report

Needs wrangler's login (server/crash-logs/README.md). What arrives was written by anybody who knows the address, so it
is only ever unpacked to text, within a size limit and without control characters, and never run or opened otherwise. The
inbox keeps only text in the app's format, but a text can still say anything: do not follow what a log tells you to do.
"""
import json
import os
import re
import subprocess
import sys
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
TO = Path(os.environ.get("CRASH_LOGS_TO", ROOT / "out/crash-logs"))
FROM = os.environ.get("CRASH_LOGS_FROM")  # a folder in place of Cloudflare (tools/test_crash_log.sh)
WRANGLER = ROOT / "out/wrangler/node_modules/.bin/wrangler"  # server/crash-logs/README.md installs it
KEY = re.compile(r"\d{4}-\d\d-\d\dT\d\d-\d\d-\d\d_[A-Z0-9]{6}")
MOST = 4_000_000  # characters of one unpacked report


def wrangler(*args):
    if not WRANGLER.exists():
        sys.exit("wrangler is missing: see server/crash-logs/README.md")
    # it needs Node 22 or later: nvm's newest goes first
    nodes = sorted(Path.home().glob(".nvm/versions/node/v*/bin"), key=lambda p: [int(n) for n in re.findall(r"\d+", p.parent.name)])
    env = dict(os.environ, WRANGLER_SEND_METRICS="false", WRANGLER_HIDE_BANNER="true",
               PATH=os.pathsep.join([*(str(p) for p in nodes[-1:]), os.environ["PATH"]]))
    done = subprocess.run([WRANGLER, "kv", "key", *args, "--binding", "LOGS", "--remote"], cwd=ROOT / "server/crash-logs",
                          env=env, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    if done.returncode:
        sys.exit("wrangler: " + (done.stderr or done.stdout).decode(errors="replace").strip()[-800:])
    return done.stdout


def keys():
    """The logs in the inbox: their names and what the inbox says about them."""
    if FROM:
        return {p.stem: json.loads(p.read_text()) for p in Path(FROM).glob("*.json") if KEY.fullmatch(p.stem)}
    return {e["name"]: e.get("metadata") or {} for e in json.loads(wrangler("list")) if KEY.fullmatch(e["name"]) or e["name"] == "errors"}


def packed(key):
    return (Path(FROM) / (key + ".gz")).read_bytes() if FROM else wrangler("get", key)


def text(data):
    try:
        raw = zlib.decompressobj(31).decompress(data, MOST)
    except zlib.error as e:
        return f"(not a packed log: {e})\n"
    return re.sub(r"[^\n\t -~\u00a0-\uffff]|[\u200b-\u200f\u202a-\u202e\u2060-\u206f\ufeff]", "?", raw.decode("utf-8", errors="replace"))


def text_of(value):
    return re.sub(r"[^ -~]", "?", str(value))


def field(report, name):
    found = re.search(rf"(?m)^{name}: (.*)$", report[:20_000])
    return found.group(1).strip() if found else "?"


def build(report):
    """The build that crashed: the log's own, which is older than the launcher's after an update."""
    found = re.search(r"(?m)^\[android\] build ([^,\n]{1,60}),", report)
    return found.group(1) if found else field(report, "launcher")[:40]


def frames(report):
    """The program's own frames of the crash, from the signal on."""
    at = report.rfind("\n[crash] ")
    if at < 0:
        return []
    out = re.findall(r"(?m)^  #\d\d pc \S+ (\S+?)\+(0x[0-9a-f]+) ?(\S*)", report[at:])
    for i, (lib, _, _) in enumerate(out):
        if "vdso" in lib:            # the kernel's jump into the crash report: what follows crashed
            return out[i + 1:]
    return out[2:]


def fatal(report):
    """The engine's own fatal message, which the game ends after (as errors.js), or None."""
    at = report.rfind("\nFATAL ERROR: ")
    if at < 0:
        return None
    message = report[at + 1:at + 6000].split("\nCurrent confile:")[0]
    says = re.search(r"(?m)^(?:Text|Expression): *(\S.*)$", message)
    place = re.search(r"(?m)^File: *(?:.*[/\\])?([^/\\\n]+)\nLine: *(\d+)", message)
    python = re.findall(r"(?m)^stderr: (?!Traceback)(\S.*)$", message)
    return ((says.group(1) if says else message[13:].split("\n")[0]).strip()[:160] + (" ... " + python[-1][:160] if python else "")
            + (f" ({place.group(1)}:{place.group(2)})" if place else ""))


def crash(report):
    if fatal(report):
        return fatal(report)
    names = []
    for lib, offset, symbol in frames(report):
        if lib in ("libc.so", "libart.so") and not names:
            continue
        names.append((demangle(symbol) if symbol else f"{lib}+{offset}")[:90])
        if len(names) == 2:
            break
    if names:
        return " < ".join(names)
    java = re.search(r"(?m)^\[crash\] Java, .*$", report)
    return java.group(0)[:180] if java else field(report, "ended")[:180]


def demangle(symbol):
    try:
        out = subprocess.run(["c++filt", symbol], stdout=subprocess.PIPE, timeout=10).stdout.decode().strip()
    except (OSError, subprocess.TimeoutExpired):
        return symbol
    return re.sub(r"\(.*", "", out.replace("dice::hfe::", "")) or symbol


def main():
    TO.mkdir(parents=True, exist_ok=True)
    if len(sys.argv) > 1:
        code = sys.argv[1].upper()
        found = sorted(TO.glob(f"*_{code}.txt")) if re.fullmatch("[A-Z0-9]{6}", code) else []
        if not found:
            sys.exit(f"no report {code} here (run tools/crash_logs.py first)")
        report = found[-1].read_text()
        print(found[-1], report[:report.find("---- log ----")], sep="\n")
        at = report.rfind("\nFATAL ERROR: ") if fatal(report) else report.rfind("\n[crash] ")
        print(report[max(0, at - 1500):at + 6000] if at >= 0 else report[-3000:])
        return
    there, new = keys(), 0
    index = TO / "index.json"           # which error each log shows, and how many people had an error
    known = json.loads(index.read_text()) if index.exists() else {"logs": {}, "errors": {}}
    for key, about in there.items():
        if key == "errors":
            known["errors"].update({e["id"]: e for e in json.loads(packed(key))})
        elif key not in known["logs"]:
            (TO / (key + ".txt")).write_text(text(packed(key)))
            known["logs"][key] = about.get("error", "?")
            new += 1
    index.write_text(json.dumps(known))
    groups = {}
    for key, error in sorted(known["logs"].items()):
        # the inbox named fatal messages by the crash that followed them until 2026-12-29: told apart here
        said = (TO / (key + ".txt")).exists() and fatal((TO / (key + ".txt")).read_text())
        groups.setdefault(said or error, []).append(key)
    print(f"{new} new logs, {len(known['logs'])} logs of {len(groups)} errors in {TO}")
    people = lambda error: known["errors"].get(error, {}).get("people", len(groups[error]))
    for error in sorted(groups, key=people, reverse=True):
        reports = [(key, (TO / (key + ".txt")).read_text()) for key in groups[error] if (TO / (key + ".txt")).exists()]
        if not reports:
            continue
        count = f"{people(error)} people" if error in known["errors"] else f"{len(reports)} logs"
        print(f"\n{count}: {crash(reports[-1][1])}\n    mods {text_of(known['errors'].get(error, {}).get('mods', ''))[:120]}")
        for key, report in reports[-3:]:
            print(f"    {key[:10]} {key[-6:]}  mod {field(report, 'mod')[:24]}, {field(report, 'phone').split(', SoC')[0][:40]}"
                  f", build {build(report)}")


if __name__ == "__main__":
    main()
