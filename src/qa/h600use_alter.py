"""Check that the tests of record 0192 fail on altered copies of its code.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import os
from pathlib import Path
import shlex
import shutil
import subprocess
import sys
import tempfile

SRC = Path(__file__).resolve().parents[1]
CC = shlex.split(os.environ.get("CC", "cc"))
FLAGS = ["-m32", "-DWKW120_ELF_TEST", "-DWH_600USE_TEST", "-std=c11", "-Wall", "-Wextra", "-Werror", "-O2"]
USE, PURE, HOST = "host/h600use.c", "host/h600pure.h", "host/hwdm600.c"

# Name, file, text, its replacement, the words of the check that must fail.
ALTERED = (
    ("dereference at the caller's IRQL", USE, "if (raised) KeRaiseIrql(DISPATCH_LEVEL, &old);", "(void)raised;", "droppedAt == DISPATCH_LEVEL"),
    ("raise to APC_LEVEL only", USE, "KeRaiseIrql(DISPATCH_LEVEL, &old)", "KeRaiseIrql(old < APC_LEVEL ? APC_LEVEL : old, &old)", "droppedAt == DISPATCH_LEVEL"),
    ("IRQL left raised", USE, "    if (raised) KeLowerIrql(old);\n", "", "irql == levels[i]"),
    ("slot number alone is a handle", USE, "return slot && *slot == generation ? slot : NULL;", "return slot && *slot ? slot : NULL;", "!Wh600EtwLive(&table, handles[100])"),
    ("one block of providers", USE, "            if (!*spare) return 0;\n", "            return 0;\n", "!spare"),
    ("generation zero given out", USE, "if (!++table->LastGeneration) ++table->LastGeneration;", "++table->LastGeneration;", "again >> 32 == 1"),
    ("129 descriptors refused", USE, "(count && !data)", "count > 128 || (count && !data)", "data, 129, data) == STATUS_SUCCESS"),
    ("dead handle written", USE, "return Wh600EtwLive(table, handle) ? STATUS_SUCCESS : STATUS_INVALID_HANDLE;",
     "return handle || !table ? STATUS_SUCCESS : STATUS_INVALID_HANDLE;", "handles[100], data, 0, NULL) == STATUS_INVALID_HANDLE"),
    ("scheme given as a dword", USE, "*bytes = sizeof(GUID);", "*bytes = sizeof(ULONG);", "bytes == sizeof(GUID)"),
    ("monitor off", USE, "0x99,0xe6,0xe5,0xa1,0x7e,0xbd,0x1a,0xea } }, 1 }", "0x99,0xe6,0xe5,0xa1,0x7e,0xbd,0x1a,0xea } }, 0 }", "*value == 1"),
    ("first line only", USE, "if (!count) return STATUS_NOT_FOUND;", "if (!count) return STATUS_NOT_FOUND;\n    count = 1;", "connects == 3"),
    ("each line at its own IRQL", USE, "                         synchronize, line.Mode,", "                         line.Irql, line.Mode,", "lines[0].Synchronize == 15"),
    ("first full descriptor only", USE, "for (i = 0; i < list->Count; ++i) {", "for (i = 0; i < 1; ++i) {", "connects == 3"),
    ("device data taken for a descriptor", USE, "full = WhAfterFull(full);", "full = (PCM_FULL_RESOURCE_DESCRIPTOR)d;", "connects == 3"),
    ("output kept with no line", USE, "    *object = NULL;\n    for (count", "    for (count", "!object"),
    ("set freed before its last line", USE, "    disconnect(object);\n    /* The lines may use the set's own lock until the last is gone. */\n    if (set) WhFree(set);\n",
     "    if (set) WhFree(set);\n    disconnect(object);\n", "!liveIn(block)"),
    ("no common lock", USE, "        if (!lock) lock = &set->Lock;\n", "", "lines[i].Lock == lines[0].Lock"),
    ("other lines left connected", USE, "    if (set) while (set->Count) disconnect(set->Other[--set->Count]);\n    disconnect(object);",
     "    disconnect(object);", "!liveIn(block)"),
    ("failed set half connected", USE, "        if (i) disconnect(*object);\n", "", "!liveIn(block)"),
    ("failed set's object given", USE, "        *object = NULL;\n", "", "!object && !disconnects"),
    ("set not freed", USE, "until the last is gone. */\n    if (set) WhFree(set);\n", "until the last is gone. */\n", "pool == before"),
    ("message refusal", PURE, "return 0xc0000225UL;", "return 0xc00000bbUL;", "0xc0000225UL"),
    ("version refusal", PURE, "return 0xc00000bbUL;", "return 0xc00000efUL;", "0xc00000bbUL"),
    ("unknown version left", PURE, "    *version = WH600_CONNECT_MESSAGE;\n", "", "version == WH600_CONNECT_MESSAGE"),
    ("service pack available", PURE, "!(version & 0xffffUL) && version", "version", "0x05010200UL"),
    ("earlier service pack refused", PURE, "(version & 0xff00UL) <= (installed & 0xff00UL)", "(version & 0xff00UL) == (installed & 0xff00UL)", "0x05010200UL, 0x05010300UL"),
    ("other version's service pack", PURE, "(version & 0xffff0000UL) == (installed & 0xffff0000UL) &&", "(version & 0xffff0000UL) <= (installed & 0xffff0000UL) &&", "0x06000000UL, 0x06010000UL"),
    ("MAXLONG given", PURE, "while (*seed == 0x7fffffffUL);", "while (0);", "< 0x7fffffffUL"),
    ("deferred dereference native only", PURE, '"ObDereferenceObjectDeferDelete", WH600_DEFER_DELETE', '"ObDereferenceObjectDeferDelete", WH600_NATIVE_ONLY', "WH600_DEFER_DELETE"),
)

# The host file has no host build: each binding is held to its text.
BINDINGS = (
    'E("ObDereferenceObjectDeferDelete", obDereferenceObjectDeferDelete)',
    'dereferenceHosted = (WH600_DEREFERENCE)kernel("ObDereferenceObject");\n        return (BOOLEAN)(dereferenceHosted != NULL);',
    "Wh600DeferDelete(dereferenceHosted, object);",
    "NTSTATUS status = Wh600EtwWriteStatus(&etwProviders, handle, event, count, data);\n    (void)activity;\n    if (!NT_SUCCESS(status)) return status;",
    "current = Wh600PowerValue(setting, &bytes);",
    "callback(setting, value, bytes, context);",
    "if (!p->Parameters.FullySpecified.ProcessorEnableMask) return STATUS_INVALID_PARAMETER;",
    "return (NTSTATUS)Wh600ConnectRefusal(&p->Version);",
    'Wh600DisconnectLines((WH600_DISCONNECT_IRQ)kernel("IoDisconnectInterrupt"),',
    "return random ? random(seed) : Wh600NextRandom(seed);",
    "return (BOOLEAN)Wh600NtDdiAvailable(version, WhLevelNtDdi(WhSystemLevel));",
    "return (BOOLEAN)Wh600ServicePackInstalled(version, WhLevelNtDdi(WhSystemLevel));",
    "    Wh600LinesInit();\n",
    '(WH600_DISCONNECT_IRQ)kernel("IoDisconnectInterrupt"), p->Translated,',
)


def bindings(text):
    return [b for b in BINDINGS if text.count(b) != 1]


def build(tree):
    image = tree / "probe"
    made = subprocess.run([*CC, *FLAGS, str(tree / "qa/h600use_test.c"), str(tree / USE), "-o", str(image)],
                          capture_output=True, text=True, timeout=300)
    if made.returncode:
        raise SystemExit("h600use_alter: a copy did not build\n" + made.stderr)
    return subprocess.run([str(image)], capture_output=True, text=True, timeout=60)


def selftest():
    texts = {name: (SRC / name).read_text(encoding="ascii") for name in (USE, PURE, HOST)}
    wrong = bindings(texts[HOST])
    if wrong:
        raise SystemExit("h600use_alter: hwdm600.c does not hold once: " + wrong[0])
    for binding in BINDINGS:
        if not bindings(texts[HOST].replace(binding, "")):
            raise SystemExit("h600use_alter: a missing binding passes: " + binding)
    with tempfile.TemporaryDirectory() as temp:
        tree = Path(temp)
        for name in ("host/h600use.h", "host/hreslist.h", USE, PURE, "qa/h600use_host.h", "qa/h600use_test.c",
                     "qa/wdxpbusquery_model.h", "qa/wdm600_host/resource.h",
                     "kernel/wdxpversion.h", "include/wkwdfroute.h"):
            (tree / name).parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(SRC / name, tree / name)
        shutil.copytree(SRC / "qa/wkw120_host", tree / "qa/wkw120_host")
        run = build(tree)
        if run.returncode:
            raise SystemExit("h600use_alter: the unaltered copy fails: " + run.stdout)
        for case, name, old, new, words in ALTERED:
            if texts[name].count(old) != 1:
                raise SystemExit("h600use_alter: not one place for " + case)
            (tree / name).write_text(texts[name].replace(old, new), encoding="ascii")
            run = build(tree)
            (tree / name).write_text(texts[name], encoding="ascii")
            if run.returncode != 1 or not run.stdout.startswith("FAIL ") or (words and words not in run.stdout):
                raise SystemExit("h600use_alter: %s: exit %d %s" % (case, run.returncode, run.stdout))
    print("h600use_alter: %d altered copies failed their checks, %d bindings held" % (len(ALTERED), len(BINDINGS)))


if __name__ == "__main__":
    sys.exit(selftest())
