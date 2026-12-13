"""Require the common event log tests to reject altered contracts.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import os
from pathlib import Path
import re
import shlex
import subprocess
import sys
import tempfile

SRC = Path(__file__).resolve().parents[1]
CC = shlex.split(os.environ.get("CC", "cc"))
NM = shlex.split(os.environ.get("NM", "nm"))
FLAGS = ["-std=c11", "-Wall", "-Wextra", "-Werror", "-O2"]
CORE = "wkevlog.c"
HEADER = "wk_evlog.h"
CONTROL = "heventctl.h"

CASES = (
    ("overwrite order", CORE,
     "pos = (pos + 1) % WK_EVLOG_CAPACITY;",
     "pos = (pos + WK_EVLOG_CAPACITY - 1) % WK_EVLOG_CAPACITY;"),
    ("level gate", CORE,
     "return level <= WK_EVLOG_WARN || level <= WkEvEnv.Load(&WkEvLevel);",
     "return WkEvValidLevel(level);"),
    ("errors always on", CORE,
     "return level <= WK_EVLOG_WARN || level <= WkEvEnv.Load(&WkEvLevel);",
     "return level != WK_EVLOG_ERROR &&\n"
     "           (level <= WK_EVLOG_WARN || level <= WkEvEnv.Load(&WkEvLevel));"),
    ("record size", HEADER, "    ULONG Args[4];", "    ULONG Args[5];"),
    ("renderer redaction scan", CORE, "    out[13] = ' ';",
     "    if (record->Tag == WK_EVLOG_WKN6) {\n"
     "        out[9] = 'k';\n"
     "        out[10] = 'e';\n"
     "        out[11] = 'y';\n"
     "    }\n"
     "    out[13] = ' ';"),
    ("copy-out version", CORE,
     "reply.Version = WK_EVLOG_VERSION;", "reply.Version = WK_EVLOG_VERSION + 1;"),
    ("IOCTL version", CONTROL,
     "request->Version != WK_EVLOG_VERSION", "request->Version < WK_EVLOG_VERSION"),
    ("IOCTL level access", CONTROL,
     "if (!canWrite) return STATUS_ACCESS_DENIED;", "(void)canWrite;"),
    ("IOCTL read access", CONTROL,
     "if (request->Level || canWrite) return STATUS_INVALID_PARAMETER;",
     "if (request->Level) return STATUS_INVALID_PARAMETER;"),
    ("mirror default off", CORE, "WkEvMirror = mirror == 1;", "WkEvMirror = mirror <= 1;"),
)


def run(directory, command):
    return subprocess.run(command, cwd=directory, capture_output=True, text=True,
                          timeout=30, env={**os.environ, "TMPDIR": str(directory)})


def require(result, code, diagnostic=""):
    if result.returncode != code or diagnostic not in result.stdout + result.stderr:
        raise SystemExit(f"wkevlog_alter: expected exit {code} and {diagnostic!r}\n"
                         f"{result.args}\n{result.stdout}{result.stderr}")


def copies(directory, originals, filename=None, old=None, new=None):
    for name, source in originals.items():
        if name == filename:
            if source.count(old) != 1:
                raise SystemExit(f"wkevlog_alter: ambiguous alteration in {name}: {old!r}")
            source = source.replace(old, new)
        (directory / name).write_text(source, encoding="ascii")


def audit_event_arguments(paths):
    allowed = {"0", "(ULONG)status"}
    for path in paths:
        if "qa" in path.parts or path.name in (CORE, HEADER):
            continue
        for call in re.finditer(r"WkEvLogEvent\(([^;]*)\);", path.read_text(encoding="latin-1")):
            args = [a.strip() for a in call.group(1).split(",")]
            if len(args) != 8 or any(a not in allowed for a in args[4:]):
                raise SystemExit(f"wkevlog_alter: unaudited event arguments in {path}: {call.group(0)}")


def selftest():
    audit_event_arguments(SRC.rglob("*.[ch]"))
    print("wkevlog_alter: every shipped event argument is audited")
    originals = {CORE: (SRC / "kernel" / CORE).read_text(encoding="ascii"),
                 HEADER: (SRC / "include" / HEADER).read_text(encoding="ascii"),
                 CONTROL: (SRC / "host" / CONTROL).read_text(encoding="ascii")}
    build = SRC / "build"
    build.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir=build, prefix="wkevlog-alter-") as tmp:
        directory = Path(tmp)
        producer = SRC / "host" / "hmain.c"
        altered_producer = directory / producer.name
        added_call = "WkEvLogEvent(WK_EVLOG_HOST, WK_EVLOG_FAIL, WK_EVLOG_ERROR, 1, mac, 0, 0, 0);"
        altered_producer.write_text(producer.read_text(encoding="ascii") +
                                    "\nvoid AddedEvent(ULONG mac) { " + added_call + " }\n",
                                    encoding="ascii")
        try:
            audit_event_arguments([altered_producer])
        except SystemExit as error:
            if "unaudited event arguments" not in str(error) or added_call not in str(error):
                raise
        else:
            raise SystemExit("wkevlog_alter: accepted an added call with an unaudited argument")
        altered_producer.unlink()
        print("wkevlog_alter: rejected an added call with an unaudited argument")

        compiler = [*CC, *FLAGS, "-I.", "-I" + str(SRC / "qa" / "units_host")]
        test = [*compiler, str(SRC / "qa" / "wkevlog_test.c")]
        image = directory / "probe"

        copies(directory, originals)
        require(run(directory, [*test, "-o", str(image)]), 0)
        require(run(directory, [str(image)]), 0, "wkevlog_test: passed")

        require(run(directory, [*compiler, "-ffreestanding", "-fno-builtin",
                                "-c", CORE, "-o", "core.o"]), 0)
        imports = run(directory, [*NM, "-u", "core.o"])
        require(imports, 0)
        if imports.stdout.strip():
            raise SystemExit(f"wkevlog_alter: core has external dependencies\n{imports.stdout}")
        print("wkevlog_alter: pristine control passed; freestanding core has no imports")

        signature = [*test, "-fsyntax-only", "-DWK_EVLOG_SIGNATURE_ONLY"]
        require(run(directory, signature), 0)
        for attempt in ("STRING", "POINTER"):
            require(run(directory, [*signature, "-DWK_EVLOG_TRY_" + attempt]), 1, "int-conversion")
        copies(directory, originals, HEADER, "ULONG arg2, ULONG arg3);",
               "ULONG arg2, ULONG arg3, const char *text);")
        require(run(directory, signature), 1, "event signature must take eight ULONG scalars")
        print("wkevlog_alter: rejected string and pointer arguments and altered API signature")

        client = SRC / "qa" / "hostctl.c"
        client_test = SRC / "build" / "hostctl_test"
        require(run(SRC, [str(client_test), str(client)]), 0)
        altered_client = directory / client.name
        client_source = {client.name: client.read_text(encoding="ascii")}
        for code, other, reply in (("WH_IOCTL_EVENTS_LEVEL", "WH_IOCTL_EVENTS", "NULL, 0"),
                                   ("WH_IOCTL_EVENTS", "WH_IOCTL_EVENTS_LEVEL", "&snapshot")):
            call = "DeviceIoControl(host, {}, &request, sizeof(request), " + reply
            copies(directory, client_source, client.name, call.format(code), call.format(other))
            require(run(SRC, [str(client_test), str(altered_client)]), 1,
                    "level && read && end && level < read && read < end")
            print(f"wkevlog_alter: rejected HOSTCTL using {other} in place of {code}")

        for rule, filename, old, new in CASES:
            copies(directory, originals, filename, old, new)
            require(run(directory, [*test, "-o", str(image)]), 0)
            require(run(directory, [str(image)]), 1, rule + ":")
            print("wkevlog_alter: rejected " + rule)


if __name__ == "__main__":
    if sys.argv[1:] != ["selftest"]:
        raise SystemExit("usage: wkevlog_alter.py selftest")
    selftest()
