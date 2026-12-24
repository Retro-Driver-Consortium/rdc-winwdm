"""Audit the shipped 0093 text and 0140 structured producers.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""

from collections import Counter
import hashlib
from pathlib import Path
import re
import subprocess
import sys

SRC = Path(__file__).resolve().parents[1]
INVENTORY = SRC / "qa" / "hostctl_collect_formats.txt"

# Include the assembly-to-C ring edge, VMM wrappers, PnP format macros,
# loader callbacks and the writer's own save diagnostics.
SINKS = {
    "WkLogWrite", "_WkLogWrite", "WkPlatDebug", "WkPlatDebugPair",
    "WkW120Debug", "_WkW120Debug", "WkW120DebugPair", "WkW120DebugPath",
    "wkDebugPathPair", "pnpRing", "plogPair", "plogTrace", "wkLog",
    "WkAvsTraceValue", "WkAvsTraceParts", "wkEventText",
    # The log that survives a hang (record 0198): its lines go to the ring.
    "WkHangPoint", "WkHangPointOn", "WkHangCallBegin", "WkHangCallEnd",
    "WkHangCallBeginOn", "WkHangCallEndOn", "wkKmdfPoint", "LogLine", "hangLine", "wkHangLine",
}
TOKEN = re.compile(
    r'/\*.*?\*/|//[^\n]*|"(?:[^"\\]|\\.)*"|'
    r"'(?:[^'\\]|\\.)*'|[a-zA-Z_]\w*|\d+|\S", re.S
)
BODY = re.compile(
    r"(?m)^[A-Za-z_][^;{}=\n]*(?:\([^;{}]*?\))\s*\{"
)
EVENT = re.compile(r"\bWkEvLogEvent\s*\(([^;]+?)\);")
EXPECTED_EVENTS = [
    ("host/hmain.c", "HOST", "START", "INFO", "0,0,0,0,0"),
    ("host/hmain.c", "HOST", "STOP", "INFO", "0,0,0,0,0"),
    ("host/hmain.c", "HOST", "FAIL", "ERROR", "1,(ULONG)status,0,0,0"),
    # The start-up refusal when no interlocked form fits the CPU (record 0104).
    ("host/hmain.c", "HOST", "FAIL", "ERROR", "1,(ULONG)status,0,0,0"),
    ("kernel/wkw120vxd_plat.c", "W120", "START", "INFO", "0,0,0,0,0"),
    ("kernel/wkw120vxd_plat.c", "W120", "STOP", "INFO", "0,0,0,0,0"),
]


def tokens(text):
    return [t for t in TOKEN.findall(text) if not t.startswith(("/*", "//"))]


def paths():
    for folder in ("kernel", "host", "kmdf/port"):
        for file in sorted((SRC / folder).rglob("*")):
            if file.suffix in (".c", ".h", ".asm"):
                yield file


def audit_events(files):
    actual = Counter()
    for file, text in files.items():
        if file.endswith("wkevlog.c"):
            continue
        for match in EVENT.finditer(text):
            parts = [re.sub(r"\s+", "", part) for part in match[1].split(",")]
            event = (file, *(x.removeprefix("WK_EVLOG_") for x in parts[:3]),
                     ",".join(parts[3:]))
            actual[event] += 1
            if parts[1] == "WK_EVLOG_FAIL" and file == "host/hmain.c":
                # Check the source assignment as well as the call expression.
                source = text[max(0, match.start() - 3000):match.start()]
                loads = re.findall(r"\bstatus\s*=\s*([^;]+);", source)
                if not loads or loads[-1] not in ("hostStart(driver, registryPath)",
                                                  "STATUS_NOT_SUPPORTED"):
                    raise AssertionError("HOST fail argument lost its loader result")
    if actual != Counter(EXPECTED_EVENTS):
        raise AssertionError(f"unexpected 0140 producers: {actual - Counter(EXPECTED_EVENTS)}")


def extract(files):
    records = []
    for file, source in files.items():
        if not any(sink in source for sink in SINKS) and not (
                file in ("kernel/wkw120vxd.c", "kernel/wkw120vxd.asm")):
            continue
        if file.endswith(".asm"):
            if re.search(r"(?m)^\s*call\s+_WkLogWrite@\d+", source):
                asm = source[source.index("_WkW120Debug:"):source.index("_WkW120DebugPort:")]
                records.append((file, "assembly-ring-edge", tokens(asm)))
            continue
        # A producer's whole body keeps callback arguments, assignments and
        # formatting helpers in the inventory even when the ring call only
        # receives a local buffer. The flat call count detects a new call
        # outside a recognised function, e.g. in a macro or callback table.
        flat = tokens(source)
        calls = [word for i, word in enumerate(flat[:-1])
                 if word in SINKS and flat[i + 1] == "("]
        if calls:
            records.append((file, "ring-calls", calls))
        for body in BODY.finditer(source):
            start = body.end() - 1
            index = start
            depth = 0
            for token in TOKEN.finditer(source, start):
                if token[0] == "{":
                    depth += 1
                elif token[0] == "}":
                    depth -= 1
                    if not depth:
                        index = token.end()
                        break
            body_tokens = tokens(source[start:index])
            if not (set(body_tokens) & SINKS or
                    (file == "kernel/wkw120vxd.c" and "Log" in body_tokens)):
                continue
            name = re.search(r"(\w+)\s*\(", body[0])[1]
            records.append((file, name, body_tokens))
    return records


def manifest(records):
    return [
        f"{file} {name} {len([v for v in parts if v.startswith(chr(34))])} "
        + hashlib.sha256(" ".join(parts).encode("latin-1")).hexdigest()
        for file, name, parts in records
    ]


def audit_adoptions():
    reports = subprocess.check_output([SRC / "build/hostctl_collect_test", "--adoptions"])
    lines = reports.decode("ascii").split("\r\n")
    actual = Counter(line for line in lines if re.match(
        r"\w+\.Adoption\.\d+\.(Binding|File|Converted|Kmdf|Framework|Status)=", line))
    expected = Counter({
        "WDM.Adoption.0.Binding=current": 2,
        "WDM.Adoption.0.File=ADOPT.SYS": 2,
        "WDM.Adoption.0.Kmdf=1": 1,
        "WDM.Adoption.0.Framework=own": 1,
        "WDM.Adoption.0.Kmdf=not available: read failed": 1,
        "WDM.Adoption.1.Binding=stale or pending": 2,
        "WDM.Adoption.1.File=STALE.SYS": 2,
    })
    if actual != expected:
        raise AssertionError(f"unexpected adoption lines {actual - expected}, missing {expected - actual}")


def selftest(dump=False):
    files = {p.relative_to(SRC).as_posix(): p.read_text(encoding="latin-1") for p in paths()}
    audit_events(files)
    records = extract(files)
    current = manifest(records)
    if dump:
        print("\n".join(current))
        return
    expected = [line for line in INVENTORY.read_text(encoding="ascii").splitlines()
                if line and not line.startswith("#")]
    if current != expected:
        for line in list((Counter(current) - Counter(expected)).elements())[:12]:
            print(f"unaudited 0093 producer or format: {line}")
        raise AssertionError("0093 producer inventory changed")
    # All unprojected input keeps an omission at its original position.
    # The runtime test exercises the shared renderer and both parsing paths.
    producer_literals = {p for _, _, parts in records for p in parts if p.startswith('"')}
    collector = (SRC / "qa" / "hostctl_collect.c").read_text(encoding="ascii")
    fixed = collector.split("static const char *const ring[] = {", 1)[1].split("};", 1)[0]
    for text in tokens(fixed):
        if text.startswith('"') and text not in producer_literals and (
                text[:-1] + r'\r\n"' not in producer_literals):
            raise AssertionError(f"ring projection lacks a corresponding producer: {text}")
    audit_adoptions()
    print(f"PASS hostctl_collect_formats_test: {len(records)} 0093 producer entries and "
          f"{len(EXPECTED_EVENTS)} 0140 producer calls and Format 1 adoption fields")


if __name__ == "__main__":
    if sys.argv[1:] not in (["selftest"], ["--inventory"]):
        sys.exit("usage: hostctl_collect_formats_test.py selftest")
    selftest(dump=sys.argv[1:] == ["--inventory"])
