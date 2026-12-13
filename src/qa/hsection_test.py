# Host test of WDMHOST.SYS's section locks and driver paging for hosted
# images (src/host/hkernel.c, WhKernelOverride): the routines' bodies run
# against modelled hosted modules, the override table is read as built, and
# the resolver is checked to reach that table on both of a hosted image's
# paths (its imports and MmGetSystemRoutineAddress). Each alteration puts a
# defect back and must be caught.
# Copyright (c) 2026 Retro Driver Consortium.
# SPDX-License-Identifier: GPL-2.0-or-later
import os
from pathlib import Path
import re
import shlex
import subprocess
import tempfile


SRC = Path(__file__).resolve().parents[1]
NAMES = ("MmLockPagableDataSection", "MmLockPagableCodeSection", "MmLockPagableImageSection",
         "MmLockPagableSectionByHandle", "MmUnlockPagableImageSection", "MmPageEntireDriver",
         "MmResetDriverPaging")


def read(name):
    return (SRC / name).read_text(encoding="ascii").replace("\r\n", "\n")


def function(source, name):
    return re.search(r"^[^\n]*\b" + name + r"\([^;{}]*?\)(?: \{[^\n]*\}|\n\{.*?^\})",
                     source, re.M | re.S)[0]


def resolver_reaches_override():
    resolve = read("host/hexport.c")
    imports = function(resolve, "resolveImport")
    kernel = imports[imports.index('if (!WhStrICmp(module, "ntoskrnl.exe")) {'):]
    kernel = kernel[:kernel.index('if (!WhStrICmp(module, "hal.dll")) {')]
    ask = "if ((p = lookup(WhKernelOverride, name))) return p;"
    assert ask in kernel, "ntoskrnl imports return the override's routine"
    assert 'real("ntoskrnl.exe", name' not in kernel[:kernel.index(ask)], \
        "the override is asked before the kernel's own routine"
    assert 'resolveImport("ntoskrnl.exe", name, TRUE, FALSE)' in function(resolve, "resolveHostedBase")
    assert "resolveHostedBase" in function(resolve, "WhResolveHostedRoutine")
    assert "WhMsiHostedRoutine(name)" in function(read("host/hkernel.c"), "mmGetSystemRoutineAddress")
    assert "WhResolveHostedRoutine" in function(read("host/hmsihlpr.c"), "WhMsiHostedRoutine")


def extract():
    kernel = read("host/hkernel.c")
    loader = read("host/hload.c")
    table = kernel[kernel.index("const WH_EXPORT WhKernelOverride[] = {"):]
    rows = [line for line in table[:table.index("};")].splitlines()
            if any('E("%s",' % n in line for n in NAMES)]
    types = kernel[kernel.index("typedef PVOID (NTAPI *WH_SECTION_LOCK)"):kernel.index("/* The kernel's lock of a name")]
    return "\n".join((
        types,
        function(kernel, "nativeLock"),
        function(kernel, "sectionLock"),
        function(kernel, "sectionCall"),
        function(kernel, "whLockData"),
        function(kernel, "whLockCode"),
        function(kernel, "whLockImage"),
        function(kernel, "whLockByHandle"),
        function(kernel, "whUnlockSection"),
        function(kernel, "whResetPaging"),
        function(kernel, "whPageEntireDriver"),
        function(loader, "WhHostedModuleLocked"),
        function(loader, "WhHostedImageBase"),
        "static const WH_EXPORT sectionTable[] = {\n" + "\n".join(rows) + "\n    { NULL, NULL }\n};\n",
    ))


HARNESS = r"""
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#define NTAPI
#define VOID void
typedef void *PVOID;
typedef unsigned char UCHAR, *PUCHAR, BOOLEAN;
typedef uintptr_t ULONG_PTR;
typedef int KIRQL;
typedef struct { const char *Name; PVOID Address; } WH_EXPORT;
typedef struct WH_MODULE { struct WH_MODULE *Next; PUCHAR Base; uint32_t Size; BOOLEAN Hosted; } WH_MODULE;
#define E(n, a) { n, (PVOID)a }
static WH_MODULE *modules;
static int WhGlobalLock, held, taken, unlockedWalks;
static WH_MODULE *readModules(void)
{
    if (held != 1) ++unlockedWalks;
    return modules;
}
#define WhModules readModules()
static void KeAcquireSpinLock(int *l, KIRQL *o) { (void)l; *o = 0; if (held) ++held; ++held; ++taken; }
static void KeReleaseSpinLock(int *l, KIRQL o) { (void)l; (void)o; --held; }
PVOID WhHostedImageBase(PVOID address);
/* The kernel's own routines, by name: kernel 0 a later one (the code lock a
 * macro, no image lock), 1 NT 4.0 (the image lock exported), 2 one with no
 * section lock at all. */
static const char *nativeLast;
static PVOID nativeArg;
static int kernelKind;
static PVOID nativeHandle = (PVOID)0x5ec7;
static PVOID NTAPI nLockData(PVOID a) { nativeLast = "MmLockPagableDataSection"; nativeArg = a; return nativeHandle; }
static PVOID NTAPI nLockImage(PVOID a) { nativeLast = "MmLockPagableImageSection"; nativeArg = a; return nativeHandle; }
static VOID NTAPI nByHandle(PVOID h) { nativeLast = "MmLockPagableSectionByHandle"; nativeArg = h; }
static VOID NTAPI nUnlock(PVOID h) { nativeLast = "MmUnlockPagableImageSection"; nativeArg = h; }
static PVOID NTAPI nPage(PVOID a) { nativeLast = "MmPageEntireDriver"; nativeArg = a; return (PVOID)0xba5e; }
static VOID NTAPI nReset(PVOID a) { nativeLast = "MmResetDriverPaging"; nativeArg = a; }
static PVOID WhSystemRoutine(const char *name)
{
    if (!strcmp(name, "MmUnlockPagableImageSection")) return (PVOID)nUnlock;
    if (!strcmp(name, "MmLockPagableSectionByHandle")) return (PVOID)nByHandle;
    if (kernelKind == 2) return NULL;
    if (!strcmp(name, "MmLockPagableDataSection")) return (PVOID)nLockData;
    if (!strcmp(name, "MmLockPagableImageSection")) return kernelKind == 1 ? (PVOID)nLockImage : NULL;
    if (!strcmp(name, "MmPageEntireDriver")) return (PVOID)nPage;
    if (!strcmp(name, "MmResetDriverPaging")) return (PVOID)nReset;
    return NULL;                    /* MmLockPagableCodeSection: a macro, never exported */
}
@CODE@
static int failures, checks;
#define CHECK(c) do { ++checks; if (!(c)) { ++failures; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)
static PVOID find(const char *name)
{
    const WH_EXPORT *e;
    for (e = sectionTable; e->Name; ++e) if (!strcmp(e->Name, name)) return e->Address;
    return NULL;
}
typedef PVOID (NTAPI *LOCK)(PVOID);
typedef VOID (NTAPI *CALL)(PVOID);
static int hostedCall(const char *name, PVOID arg)
{
    CALL c = (CALL)find(name);
    nativeLast = NULL;
    if (c) c(arg);
    return c && !nativeLast;
}
static int nativeCall(const char *name, PVOID arg, const char *expect)
{
    CALL c = (CALL)find(name);
    nativeLast = NULL;
    if (c) c(arg);
    return c && nativeLast && !strcmp(nativeLast, expect) && nativeArg == arg;
}
int main(void)
{
    static UCHAR system[0x1000], first[0x3001], second[0x2000];
    WH_MODULE kernel = { NULL, system, sizeof(system), 0 }, a = { NULL, first, sizeof(first) - 1, 1 },
        b = { NULL, second, sizeof(second), 1 };
    LOCK lock;
    const char *const names[] = { @NAMES@ };
    unsigned i;
    kernel.Next = &a; a.Next = &b; modules = &kernel;
    for (i = 0; i < sizeof(names) / sizeof(names[0]); ++i) CHECK(find(names[i]) != NULL);
    /* A hosted image's sections: the handle is the address, the kernel not asked. */
    nativeLast = NULL;
    lock = (LOCK)find("MmLockPagableDataSection");
    CHECK(lock && lock(first + 0x1234) == first + 0x1234 && !nativeLast);
    lock = (LOCK)find("MmLockPagableCodeSection");
    CHECK(lock && lock(second + 0x10) == second + 0x10 && !nativeLast);
    lock = (LOCK)find("MmLockPagableImageSection");
    CHECK(lock && lock(second + 0x20) == second + 0x20 && !nativeLast);
    CHECK(hostedCall("MmLockPagableSectionByHandle", first + 0x1234));
    CHECK(hostedCall("MmUnlockPagableImageSection", first + 0x1234));
    CHECK(hostedCall("MmResetDriverPaging", first + 0x40));
    lock = (LOCK)find("MmPageEntireDriver");
    CHECK(lock && lock(first + 0x2abc) == first && lock(first) == first && !nativeLast);
    CHECK(lock && lock(second + sizeof(second) - 1) == second);
    CHECK(WhHostedImageBase(first + a.Size) == NULL);  /* one past the end: in no image */
    CHECK(WhHostedImageBase(system + 8) == NULL);              /* a module the kernel loaded */
    /* A native image's sections and handles: the kernel's own routines. */
    lock = (LOCK)find("MmLockPagableDataSection");
    CHECK(lock && lock(system + 8) == nativeHandle && !strcmp(nativeLast, "MmLockPagableDataSection"));
    lock = (LOCK)find("MmLockPagableCodeSection");             /* a macro of the data lock */
    CHECK(lock && lock(system + 8) == nativeHandle && !strcmp(nativeLast, "MmLockPagableDataSection"));
    lock = (LOCK)find("MmLockPagableImageSection");            /* not exported: the data lock */
    CHECK(lock && lock(system + 8) == nativeHandle && !strcmp(nativeLast, "MmLockPagableDataSection"));
    CHECK(nativeCall("MmLockPagableSectionByHandle", nativeHandle, "MmLockPagableSectionByHandle"));
    CHECK(nativeCall("MmUnlockPagableImageSection", nativeHandle, "MmUnlockPagableImageSection"));
    CHECK(nativeCall("MmResetDriverPaging", system + 8, "MmResetDriverPaging"));
    lock = (LOCK)find("MmPageEntireDriver");
    CHECK(lock && lock(system + 8) == (PVOID)0xba5e && !strcmp(nativeLast, "MmPageEntireDriver"));
    /* NT 4.0: the code lock is the exported image lock. */
    kernelKind = 1;
    lock = (LOCK)find("MmLockPagableCodeSection");
    CHECK(lock && lock(system + 8) == nativeHandle && !strcmp(nativeLast, "MmLockPagableImageSection"));
    lock = (LOCK)find("MmLockPagableImageSection");
    CHECK(lock && lock(system + 8) == nativeHandle && !strcmp(nativeLast, "MmLockPagableImageSection"));
    /* No section lock at all: the address answered, and never handed on as a handle. */
    kernelKind = 2;
    nativeLast = NULL;
    lock = (LOCK)find("MmLockPagableDataSection");
    CHECK(lock && lock(system + 8) == system + 8 && !nativeLast);
    CHECK(hostedCall("MmUnlockPagableImageSection", system + 8));
    CHECK(hostedCall("MmLockPagableSectionByHandle", system + 8));
    lock = (LOCK)find("MmPageEntireDriver");
    CHECK(lock && lock(system + 8) == system + 8);
    i = (unsigned)taken;
    WhHostedImageBase(first + 1);
    CHECK(unlockedWalks == 0 && held == 0 && taken == (int)i + 1);   /* the walk under WhGlobalLock, once, not nested */
    printf("hsection_test: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
"""


ALTERATIONS = (
    ("image-section", 'E("MmLockPagableImageSection", whLockImage)',
     'E("MmLockPagableImageSectionWrong", whLockImage)'),
    ("page-base", "    if (base) return base;", "    if (base) return address;"),
    ("page-end", "(ULONG_PTR)address - (ULONG_PTR)module->Base < module->Size", "(ULONG_PTR)address - (ULONG_PTR)module->Base <= module->Size"),
    ("page-hosted", "if (module->Hosted && (ULONG_PTR)address", "if ((ULONG_PTR)address"),
    ("page-lock", "    KeAcquireSpinLock(&WhGlobalLock, &old);\n"
     "    module = WhHostedModuleLocked(address);\n"
     "    base = module ? module->Base : NULL;\n"
     "    KeReleaseSpinLock(&WhGlobalLock, old);",
     "    KeAcquireSpinLock(&WhGlobalLock, &old);\n"
     "    KeReleaseSpinLock(&WhGlobalLock, old);\n"
     "    module = WhHostedModuleLocked(address);\n"
     "    base = module ? module->Base : NULL;"),
    ("native-lock", "    if (WhHostedImageBase(address)) return address;\n    native", "    return address;\n    native"),
    ("native-handle", "    if (WhHostedImageBase(handle) || !nativeLock", "    if (1 || !nativeLock"),
    ("code-image", '    if (!p) p = WhSystemRoutine("MmLockPagableImageSection");\n', ""),
    ("lockless-handle", ' || !nativeLock("MmLockPagableDataSection")) return;', ") return;"),
)


def run(cc, folder, name, code):
    source = folder / (name + ".c")
    exe = folder / name
    names = ", ".join('"%s"' % n for n in NAMES)
    source.write_text(HARNESS.replace("@CODE@", code).replace("@NAMES@", names), encoding="ascii")
    built = subprocess.run(cc + ["-std=c11", "-Wall", "-Wextra", "-Werror", "-O2", str(source), "-o", str(exe)],
                           capture_output=True, text=True)
    if built.returncode:
        return None, built.stderr
    ran = subprocess.run([str(exe)], capture_output=True, text=True)
    return ran.returncode, ran.stdout


def main():
    resolver_reaches_override()
    cc = shlex.split(os.environ.get("CC", "cc"))
    code = extract()
    build = SRC / "build"
    build.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir=build) as folder:
        path = Path(folder)
        status, out = run(cc, path, "base", code)
        print(out, end="")
        if status != 0:
            raise SystemExit("hsection_test: the unaltered routines failed")
        for label, old, new in ALTERATIONS:
            assert code.count(old) == 1, label
            status, out = run(cc, path, "alt", code.replace(old, new))
            if status is None:
                raise SystemExit("hsection_test: altered copy %s failed to compile\n%s" % (label, out))
            if status == 0:
                raise SystemExit("hsection_test: altered copy %s not caught" % label)
            print("  altered copy %-14s caught" % label)
    print("hsection_test: passed")


if __name__ == "__main__":
    main()
