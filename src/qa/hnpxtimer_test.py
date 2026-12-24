"""Builds and runs qa/hnpxtimer_test.c over the host's own text: the timer
part of host/hnpxtimer.c, the System call machinery of host/hmain.c, the
lookups of host/hexport.c and the entry of WKNPX.SYS (design record 0183,
section 4.4). Then altered copies: each must build and fail its named check.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import os
from pathlib import Path
import shlex
import subprocess
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parent))
from ntke_integration_test import RESOLVER_FIXTURE  # noqa: E402

SRC = Path(__file__).resolve().parents[1]
CC = shlex.split(os.environ.get("CC", "cc"))
FLAGS = ["-m32", "-std=gnu11", "-Wall", "-Wextra", "-Werror", "-Wno-unused-function", "-O2", "-pthread"]
FILES = ("host/hnpxtimer.c", "host/hmain.c", "host/hexport.c", "host/hload.c", "qa/wknpx_test.c")

# hload.c's side: its own types, the names an image asks for made as the
# counted 16-bit strings it passes.
LOADER_FIXTURE = """#include <stddef.h>
#include <string.h>
#include <strings.h>
#include "hmsihlpr.h"
typedef void *PVOID;
typedef int BOOLEAN;
typedef unsigned short WCHAR;
typedef struct { unsigned short Length, MaximumLength; WCHAR *Buffer; } UNICODE_STRING, *PUNICODE_STRING;
typedef struct { const char *Name; PVOID Address; } WH_EXPORT;
#define NTAPI
#define WhStrICmp strcasecmp
static int WhUsbHcAttach, WhUsbHcDetach, WhUsbHcDelete;
#define WhUsbHcAttach (&WhUsbHcAttach)
#define WhUsbHcDetach (&WhUsbHcDetach)
#define WhUsbHcDelete (&WhUsbHcDelete)
PVOID WhResolveHostedRoutine(const char *name);
PVOID WhResolveImportForLink(const char *dll, const char *name, BOOLEAN usbdTable);
"""
LOADER_CALLS = """
PVOID testImport(const char *name) { return hostedImport("ntoskrnl.exe", name, 0); }
PVOID testRunTime(const char *name)
{
    PVOID (NTAPI *installed)(PUNICODE_STRING) =
        (PVOID (NTAPI *)(PUNICODE_STRING))hostedImport("ntoskrnl.exe", "MmGetSystemRoutineAddress", 0);
    WCHAR text[64];
    UNICODE_STRING s;
    unsigned int i;
    for (i = 0; name[i]; ++i) text[i] = (unsigned char)name[i];
    text[i] = '!';                      /* the string is counted, not ended */
    s.Buffer = text;
    s.Length = (unsigned short)(i * 2);
    s.MaximumLength = sizeof(text);
    return installed ? installed(&s) : NULL;
}
"""

CASES = (
    ("the shared answer before the host's", "host/hexport.c", "        if ((p = WhNpxTimerLookup(name))) return p;\n", "",
     "resolver: the host's timer routine by import and at run time on a verified kernel"),
    ("the host's pair before the kernel's own", "host/hexport.c",
     "        if (WhXpSListLookup(name, TRUE, &p)) return p;\n"
     '        if ((p = real("ntoskrnl.exe", name, usbdTable))) return p;\n', "",
     "resolver: the floating point pair on a verified kernel, NT 4.0 its own"),
    ("offered on a kernel that fails its checks", "host/hnpxtimer.c", "           WhTimerResCheck(timerRow, &image) : 1;",
     "           (WhTimerResCheck(timerRow, &image), 0) : 1;",
     "resolver: the shared answer on a kernel that fails its checks"),
    ("published without the factory", "host/hnpxtimer.c", "    if (!step && !systemReady) step = 6;\n", "    (void)systemReady;\n",
     "not published when the factory's thread cannot be made"),
    ("the factory's failure not seen", "host/hmain.c",
     "    status = systemStartThread(systemFactory, NULL);\n    if (!NT_SUCCESS(status)) return;\n",
     "    status = systemStartThread(systemFactory, NULL);\n    (void)status;\n",
     "not published when the factory's thread cannot be made"),
    ("a release step tried where never published", "host/hnpxtimer.c", "    if (!timerPublished) return;\n", "",
     "nothing to release and nothing logged where never published"),
    ("code without the execute flag taken", "host/hnpxtimer.c", "(section->Characteristics & IMAGE_SCN_MEM_EXECUTE) != 0",
     "(section->Characteristics & (0x20 | IMAGE_SCN_MEM_EXECUTE)) != 0", "a section of code without the execute flag refused"),
    ("the work run inline", "host/hnpxtimer.c", "WhRunOnNewThread(timerWork, &call)", "timerWork(&call)",
     "the work on a new thread for a System caller at PASSIVE_LEVEL"),
    ("the work not checking its context", "host/hnpxtimer.c",
     "    if (!timerContext()) {\n        WhLog(\"host: timer resolution: work found", "    if (0) {\n        WhLog(\"host: timer resolution: work found",
     "a worker outside the System process does nothing"),
    ("the call not checking its context", "host/hnpxtimer.c",
     "    if (!timerContext()) {\n        WhLog(\"host: timer resolution: a call", "    if (0) {\n        WhLog(\"host: timer resolution: a call",
     "no service of the kernel called from a wrong context"),
    ("the level not checked", "host/hnpxtimer.c", "    return KeGetCurrentIrql() == PASSIVE_LEVEL && IoGetCurrentProcess()",
     "    return IoGetCurrentProcess()", "a worker above PASSIVE_LEVEL does nothing"),
    ("the context not checked after the event", "host/hnpxtimer.c",
     "    if (timerContext()) return STATUS_SUCCESS;\n    KeSetEvent(", "    if (KeGetCurrentIrql() <= APC_LEVEL) return STATUS_SUCCESS;\n    KeSetEvent(",
     "a coarser set refused after the event changes no count"),
    ("the event kept by refused work", "host/hnpxtimer.c",
     "    if (timerContext()) return STATUS_SUCCESS;\n    KeSetEvent(&timerEvent, IO_NO_INCREMENT, FALSE);\n",
     "    if (timerContext()) return STATUS_SUCCESS;\n", "caseContextLost ended by signal"),
    ("a run-time lookup without the host's routines", "host/hexport.c", "        if ((p = WhNpxTimerLookup(name))) return p;\n",
     "        if (!runtime && (p = WhNpxTimerLookup(name))) return p;\n",
     "resolver: the host's timer routine by import and at run time on a verified kernel"),
    ("the run-time entry not asking the resolver", "host/hexport.c",
     '    return resolveImport("ntoskrnl.exe", name, TRUE, FALSE);\n',
     '    return resolveImport("hal.dll", name, TRUE, FALSE);\n',
     "resolver: the host's timer routine by import and at run time on a verified kernel"),
    ("the event not waited for", "host/hnpxtimer.c",
     "    KeWaitForSingleObject(&timerEvent, Executive, KernelMode, FALSE, NULL);\n    if (timerContext())", "    if (timerContext())",
     "a call waits for the held event"),
    ("the event not taken by the shutdown's step", "host/hnpxtimer.c",
     "    status = timerEnter();\n    if (status != STATUS_SUCCESS) return status;\n    status = (NTSTATUS)WhTimerResShutdownStep",
     "    status = (NTSTATUS)WhTimerResShutdownStep", "the shutdown's step waits for the held event"),
    ("admission not closed", "host/hnpxtimer.c", "    WK_XCHG(&timer.Closed, 1);\n", "",
     "a set waiting at the shutdown never reaches the kernel"),
    ("an unfinished release taken for a finished one", "host/hnpxtimer.c", "    if (status != STATUS_SUCCESS) WhLog(\"host: shutdown: timer",
     "    if (!NT_SUCCESS(status)) WhLog(\"host: shutdown: timer", "a release past its bound logged"),
    ("a fresh bound for the last wait", "host/hmain.c", "        status = systemWait(call->Thread, &call->Bound);\n",
     "        call->Bound.Start = systemTick();\n        status = systemWait(call->Thread, &call->Bound);\n",
     "the last wait has only the remainder"),
    ("MmGetSystemRoutineAddress not asking the resolver", "host/hload.c",
     "    return address ? address : WhResolveHostedRoutine(name);\n", "    return address ? address : (PVOID)NULL;\n    (void)WhResolveHostedRoutine;\n",
     "resolver: the host's timer routine by import and at run time on a verified kernel"),
    ("MmGetSystemRoutineAddress reading half the name", "host/hload.c",
     "WhMsiHostedLookup(name->Buffer, name->Length, hostedRuntimeRoutine)", "WhMsiHostedLookup(name->Buffer, name->Length / 2, hostedRuntimeRoutine)",
     "resolver: the host's timer routine by import and at run time on a verified kernel"),
    ("another routine installed as MmGetSystemRoutineAddress", "host/hload.c",
     '        if (!WhStrICmp(name, "MmGetSystemRoutineAddress")) return (PVOID)hostedSystemRoutine;\n',
     "        (void)hostedSystemRoutine;\n",
     "resolver: the host's timer routine by import and at run time on a verified kernel"),
    ("a longer bound", "host/hnpxtimer.c", "WhRunOnNewThreadBounded(timerShutdownWork, NULL, 5)",
     "WhRunOnNewThreadBounded(timerShutdownWork, NULL, 10)", "no wait longer than the bound"),
    ("a shorter bound", "host/hnpxtimer.c", "WhRunOnNewThreadBounded(timerShutdownWork, NULL, 5)",
     "WhRunOnNewThreadBounded(timerShutdownWork, NULL, 1)", "the worker waited for as long as its bound"),
    ("the shutdown step's answer dropped", "host/hnpxtimer.c", "    status = (NTSTATUS)WhTimerResShutdownStep(&timer, &timerOps);",
     "    status = STATUS_SUCCESS;\n    WhTimerResShutdownStep(&timer, &timerOps);", "a refused release at shutdown logged"),
    ("WKNPX: the outer save left when the inner fails", "qa/wknpx_test.c",
     "        check(NT_SUCCESS(KeRestoreFloatingPointState(&save)), \"the outer save restored without the inner\");\n", "",
     "WKNPX: no save left whatever the inner one does"),
    ("WKNPX: the inner save's failure not reported", "qa/wknpx_test.c", "        check(FALSE, \"the inner save\");\n", "",
     "WKNPX: a failed save reported"),
    ("WKNPX: the refused restores asked of NT 4.0", "qa/wknpx_test.c", "    if (hostServes())\n        check(!NT", "    if (build)\n        check(!NT",
     "WKNPX: the refused restores of the nested case"),
    ("WKNPX: a missing thread not answered", "qa/wknpx_test.c", "        IoDeleteSymbolicLink(&link);\n        IoDeleteDevice(device);\n        return status;",
     "        return STATUS_SUCCESS;", "WKNPX: a load without its thread fails"),
    ("WKNPX: the device left by a missing link", "qa/wknpx_test.c",
     "        DbgPrint(\"WKNPX: no link (%x)\\n\", status);\n        IoDeleteDevice(device);\n", "", "WKNPX: nothing stays of a failed load"),
    ("WKNPX: the device left closed", "qa/wknpx_test.c", "    device->Flags &= ~DO_DEVICE_INITIALIZING;\n", "",
     "WKNPX: the device can be opened after the load"),
)


def read():
    return {name: (SRC / name).read_text(encoding="ascii") for name in FILES}


def cut(text, start, end):
    begin = text.index(start)
    return text[begin:text.index(end, begin)]


def function(text, start):
    return cut(text, start, "\n}\n") + "\n}\n"


def parts(texts):
    """The production text of each header the C file includes."""
    main, glue, resolver = texts["host/hmain.c"], texts["host/hnpxtimer.c"], texts["host/hexport.c"]
    system = '#include "hsysthread.h"\n' + cut(main, "/* The System factory runs", "static WORK_QUEUE_ITEM shutdownWork;")
    timer = glue[glue.index("typedef NTSTATUS (NTAPI *TIMER_SET)"):]
    for name, to in (("(TIMER_SET)(timerBase + timerRow->SetStub)", "kernelSet"),
                     ("(TIMER_QUERY)(timerBase + timerRow->QueryStub)", "kernelQuery")):
        assert timer.count("(" + name + ")") == 1, name
        timer = timer.replace("(" + name + ")", to)
    # The resolver whole, with every provider but the kernel's own, the
    # host's of record 0183 and the shared answers empty.
    fixture = RESOLVER_FIXTURE
    for old, new in (
            ("#define lookup(...) NULL\n", "PVOID testShared(const char *name);\nPVOID testNative(const char *name);\n"
             "PVOID WhNpxTimerLookup(const char *name);\n"
             "#define lookup(table, name) (strstr(#table, \"WkSvcExports\") ? testShared(name) : NULL)\n"),
            ("#define WhNpxTimerLookup(name) ((void)(name), NULL)\n", ""),
            ("#include <strings.h>\n", "#include <string.h>\n#include <strings.h>\n"),
            ("static int WhApproximate600 = TRUE, WhSystemLevel = WH_LEVEL_600, WhNtVersion = 0x0400;\n",
             "static int WhApproximate600 = TRUE;\nint WhSystemLevel = WH_LEVEL_600, WhNtVersion = 0x0400;\n"),
            ("    if (!WhStrICmp(name, \"ExIsResource", "    if (testNative(name)) return testNative(name);\n"
             "    if (!WhStrICmp(name, \"ExIsResource")):
        assert fixture.count(old) == 1, old
        fixture = fixture.replace(old, new)
    lookups = fixture + resolver[resolver.index("static BOOLEAN fastMutexFallbackAllowed("):]
    load = texts["host/hload.c"]
    loader = (LOADER_FIXTURE + cut(load, "static const WH_EXPORT hcKernelRoutines[]", "/* The verified KMDF library's MmGetSystemRoutineAddress") +
              function(load, "static PVOID hostedImport(") + LOADER_CALLS)
    return {"timer-loader.c": loader, "timer-system.h": system, "timer-glue.h": timer, "timer-resolver.c": lookups,
            "wknpx-entry.h": function(texts["qa/wknpx_test.c"], "NTSTATUS NTAPI DriverEntry("),
            "wknpx-nested.h": function(texts["qa/wknpx_test.c"], "static VOID nested(VOID)\n")}


def run(texts, folder):
    for name, text in parts(texts).items():
        (folder / name).write_text(text, encoding="ascii")
    image = folder / "hnpxtimer_test"
    objects = []
    for name in ("timer-resolver", "timer-loader"):
        objects.append(str(folder / (name + ".o")))
        subprocess.run([*CC, "-m32", "-std=gnu11", "-Wall", "-Wextra", "-Werror", "-I" + str(SRC / "host"), "-c",
                        str(folder / (name + ".c")), "-o", objects[-1]], check=True)
    subprocess.run([*CC, *FLAGS, "-I" + str(folder), "-I" + str(SRC / "host"), "-I" + str(SRC / "qa"),
                    str(SRC / "qa" / "hnpxtimer_test.c"), *objects, "-o", str(image)], check=True)
    return subprocess.run([str(image)], capture_output=True, text=True, timeout=600)


def selftest():
    base = read()
    with tempfile.TemporaryDirectory() as temp:
        folder = Path(temp)
        result = run(base, folder)
        print(result.stdout, end="")
        assert result.returncode == 0
        for name, path, old, new, expect in CASES:
            assert base[path].count(old) == 1, name
            texts = dict(base)
            texts[path] = texts[path].replace(old, new)
            result = run(texts, folder)
            assert result.returncode and "FAIL " + expect in result.stdout, (name, result.stdout)
    print(f"hnpxtimer_test: {len(CASES)} altered copies caught")


if __name__ == "__main__":
    selftest()
