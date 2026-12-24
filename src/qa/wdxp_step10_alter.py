"""Reject altered descriptor validation, verify ownership and IAT data binding.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
from pathlib import Path
import re
import signal
import subprocess
import tempfile

from vmm_entry_test import body
from wdxp_step1_alter import CC, FLAGS, SRC, check


def data_case(directory, path=None, before=None, after=None, assertion=None, args=("data",)):
    for name in ("qa/avstream_bind_test.c", "host/hload.c", "host/hxpdata.h",
                 "kernel/wdxpdata.h", "kernel/wkpe.h"):
        copy = directory / name
        copy.parent.mkdir(exist_ok=True)
        text = (SRC / name).read_text(encoding="ascii")
        if name == path:
            assert text.count(before) == 1, (name, before)
            text = text.replace(before, after)
        copy.write_text(text, encoding="ascii")
    probe = directory / "probe"
    subprocess.run([*CC, *FLAGS, "-m32", "-fshort-wchar",
                    "-I" + str(SRC / "host"), "-I" + str(SRC / "kernel"),
                    str(directory / "qa/avstream_bind_test.c"), str(SRC / "rt/rtsha256.c"),
                    "-o", str(probe)],
                   check=True)
    run = subprocess.run([str(probe), *args], cwd=directory, capture_output=True, text=True)
    if path:
        assert run.returncode == -signal.SIGABRT and assertion in run.stderr, run
    else:
        run.check_returncode()


def data_resolver_case(directory):
    # Compile the production data paths with platform queries under fixture control.
    host = (SRC / "host/hexport.c").read_text(encoding="ascii")
    kernel = (SRC / "host/hkernel.c").read_text(encoding="ascii")
    vmm = (SRC / "kernel/vxd_loader.c").read_text(encoding="ascii")
    fallback = re.search(r"static BOOLEAN hostDebuggerEnabled[^;]*;", kernel).group()
    table = re.search(r"const WH_EXPORT WhXpDataFallback\[\] = \{.*?\n\};", kernel, re.S).group()
    # The first top-level block resolves kernel data before routine imports.
    nt_data, data_end, _ = body(host, "resolveImport").partition("\n    }\n")
    assert data_end
    nt_data += data_end
    # The VMM data block ends where the routine block opens.
    vmm_data = body(vmm, "WkLoaderLookup").split("    {\n        BOOLEAN halModule", 1)[0]
    vmm_cells = vmm[vmm.index("static BOOLEAN vmmDebuggerEnabled"):vmm.index("static unsigned short vmm95Csd")]
    probe = directory / "resolvers.c"
    probe.write_text(r"""
#include <assert.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <strings.h>
#include "wdxpdata.h"
#include "wdxp9x.h"
typedef unsigned char BOOLEAN;
typedef uint32_t ULONG;
typedef void *PVOID;
#define FALSE 0
#define TRUE 1
#include "hxpdata.h"

typedef struct { const char *Name; PVOID Address; } WH_EXPORT;
#define E(name, address) { name, (PVOID)(address) }
""" + fallback + "\n" + table + r"""
static BOOLEAN nativeDebugger = 1, oemTag;
static uintptr_t rangeStart;
static PVOID WhXpNt4RangeFallback(void) { return rangeStart ? &rangeStart : NULL; }
static PVOID WhXpOemTagFallback(void) { return &oemTag; }
static unsigned calls, nativeAvailable, WhNtVersion = 0x0400;
static BOOLEAN regionEnter, regionLeave;
static PVOID WhNt3RegionOverride(BOOLEAN enter)
{
    return enter ? &regionEnter : &regionLeave;
}
#define WhMutexRoutine(name) NULL
#define WhStrICmp strcasecmp
static PVOID WhSystemData(const char *name, unsigned bytes)
{
    if (!strcmp(name, "MmSystemRangeStart")) { assert(bytes == 4); return NULL; }
    if (!strcmp(name, "NlsMbOemCodePageTag")) { assert(bytes == 1); return NULL; }
    assert(!strcmp(name, "KdDebuggerEnabled") && bytes == sizeof(BOOLEAN));
    ++calls;
    return nativeAvailable ? &nativeDebugger : NULL;
}
"""
        + """
static PVOID lookup(const WH_EXPORT *table, const char *name)
{""" + body(host, "lookup") + """}
static int sameImport(const char *a, const char *b)
{""" + body(host, "sameImport") + """}
static PVOID nt(const char *module, const char *name)
{""" + nt_data.replace(
        "    const WH_EXPORT *approximate = (const WH_EXPORT *)WhLevelApproximateTable(WhApproximate, WhApproximateExports);\n", ""
    ) + r"""
    return NULL;
}
typedef struct { PVOID (*Lookup)(const char *); } WK_MODULE_HOOK;
#define WK_MODULE_HOOKS(modules) 0
#define WkModuleHookFind(modules, module, equal) ((const WK_MODULE_HOOK *)NULL)
static const signed char WkVxdNumberProcessors = 1;
""" + vmm_cells + r"""
static unsigned debuggerFixture, debuggerQueries;
static unsigned WkVmmTestDebugInstalled(void) { ++debuggerQueries; return debuggerFixture; }
static int kmdfEnabled;
static BOOLEAN WkKmdfDebuggerEnabled;
static BOOLEAN windows95;

static BOOLEAN WkPlat31IsWindows95(void)
{
    return windows95;
}
static int lower(int c)
{""" + body(vmm, "lower") + """}
static int same(const char *a, const char *b)
{""" + body(vmm, "same") + """}
static PVOID win95AddressLimit(const char *name)
{""" + body(vmm, "win95AddressLimit") + """}
static int ordinaryRoutine;
static PVOID win95(const char *module, const char *name)
{""" + vmm_data.replace("    const EXPORT *e;\n", "") + r"""
    return &ordinaryRoutine;
}
int main(void)
{
    static const char *held[] = {
        "HalDispatchTable", "KdDebuggerEnabled", "MmHighestUserAddress",
        "MmSystemRangeStart", "MmUserProbeAddress", "NlsMbOemCodePageTag"
    };
    unsigned i;
    PVOID const *highestUser, *systemStart;
    const ULONG *userProbe;
    const BOOLEAN *cell = nt("ntoskrnl.exe", "KdDebuggerEnabled");
    assert(calls == 1 && cell == &hostDebuggerEnabled && !*cell);
    assert(nt("ntoskrnl.exe", "KdDebuggerEnabled") == cell && calls == 2);
    nativeAvailable = 1;
    assert(nt("ntoskrnl.exe", "KdDebuggerEnabled") == &nativeDebugger && calls == 3);
    assert(!nt("ntoskrnl.exe", "MmSystemRangeStart"));
    rangeStart = 0x80000000UL;
    assert(nt("ntoskrnl.exe", "MmSystemRangeStart") == &rangeStart);
    assert(nt("ntoskrnl.exe", "NlsMbOemCodePageTag") == &oemTag);
    assert(!nt("hal.dll", "NlsMbOemCodePageTag"));
    assert(nt("ntoskrnl.exe", "KeEnterCriticalRegion") == NULL);
    WhNtVersion = 0x0310;
    assert(nt("ntoskrnl.exe", "KeEnterCriticalRegion") == &regionEnter);
    assert(nt("hal.dll", "KeLeaveCriticalRegion") == &regionLeave);
    assert(nt("other.dll", "KeLeaveCriticalRegion") == NULL);
    assert(win95("ntoskrnl.exe", "KeNumberProcessors") == &WkVxdNumberProcessors);
    assert(win95("hal.dll", "KeNumberProcessors") == &WkVxdNumberProcessors);
    assert(win95("other.dll", "KeNumberProcessors") == NULL);
    assert(win95("hal.dll", "DbgPrint") == &ordinaryRoutine);
    for (i = 0; i < sizeof(held) / sizeof(held[0]); ++i) {
        assert(win95("ntoskrnl.exe", held[i]) == NULL);
        assert(win95("hal.dll", held[i]) == NULL);
    }
    /* Off Windows 95 the debugger cell is never sampled. */
    assert(!debuggerQueries);
    windows95 = 1;
    highestUser = win95("ntoskrnl.exe", "MmHighestUserAddress");
    systemStart = win95("ntoskrnl.exe", "MmSystemRangeStart");
    userProbe = win95("ntoskrnl.exe", "MmUserProbeAddress");
    assert(highestUser && (uintptr_t)*highestUser == 0x7ffeffffUL);
    assert(systemStart && (uintptr_t)*systemStart == 0xc0000000UL);
    assert(userProbe && *userProbe == 0x7fff0000UL);
    for (i = 0; i < sizeof(held) / sizeof(held[0]); ++i)
        assert(win95("hal.dll", held[i]) == NULL);
    assert(win95("ntoskrnl.exe", "HalDispatchTable") == NULL);
    assert(win95("ntoskrnl.exe", "NlsMbOemCodePageTag") == NULL);
    /* Windows 95's ntoskrnl.exe debugger cell: VMM's debugger installation,
     * sampled once at the first bind. */
    cell = win95("ntoskrnl.exe", "KdDebuggerEnabled");
    assert(cell == &vmmDebuggerEnabled && !*cell && debuggerQueries == 1);
    debuggerFixture = 1;
    assert(!*cell && debuggerQueries == 1);
    assert(win95("ntoskrnl.exe", "KdDebuggerEnabled") == cell);
    assert(!*cell && debuggerQueries == 1);
    /* A fresh loader with an installed debugger samples TRUE. The
     * already-bound address retains that value across disconnect. */
    vmmDebuggerSampled = FALSE;
    cell = win95("ntoskrnl.exe", "KdDebuggerEnabled");
    assert(*cell && debuggerQueries == 2);
    debuggerFixture = 0;
    assert(*cell && debuggerQueries == 2);
    assert(!win95("hal.dll", "KdDebuggerEnabled"));
    /* Record 0084: with the KMDF step on, ntoskrnl.exe gives its debugger cell; hal.dll never does. */
    kmdfEnabled = 1;
    assert(win95("ntoskrnl.exe", "KdDebuggerEnabled") == &WkKmdfDebuggerEnabled);
    assert(win95("hal.dll", "KdDebuggerEnabled") == NULL);
    assert(win95("ntoskrnl.exe", "MmHighestUserAddress") == highestUser);
    return 0;
}
""", encoding="ascii")
    binary = directory / "resolvers"
    subprocess.run([*CC, *FLAGS, "-I" + str(SRC / "host"), "-I" + str(SRC / "kernel"),
                    str(probe), "-o", str(binary)], check=True)
    subprocess.run([str(binary)], cwd=directory, check=True)


def selftest():
    with tempfile.TemporaryDirectory() as temp:
        directory = Path(temp)
        check(directory, "descriptor control", "wdmrtl.c", None, None, "wdmrtl_test.c",
              [], helpers=("kernel/wdmsd.c", "host/hmathc.c"))
        check(directory, "invalid deny ACE accepted", "wdmrtl.c",
              "if ((aceSize & 3) || !aceSid(ace, aceSize, 8)) return 0;",
              "if ((aceSize & 3) || ((!strict || type != 1) && !aceSid(ace, aceSize, 8))) return 0;",
              "wdmrtl_test.c", [], helpers=("kernel/wdmsd.c", "host/hmathc.c"),
              failure="valid(sizeof(words), bytes) == 0")
        flags = ["-DWK_HOST_TEST", "-I" + str(SRC / "qa/vmm_hio_host"), "-I" + str(SRC / "include")]
        helpers = ("kernel/vxd_sched.c", "kernel/vxd_obj.c", "host/hmathc.c")
        check(directory, "verify ownership control", "vxd_hio.c", None, None,
              "vmm_hio_test.c", flags, helpers=helpers)
        check(directory, "retained verify device reference", "vxd_hio.c",
              "    if (WkPlat31IsWindows95()) WkSchedSetDeviceToVerify(irp->Tail.Overlay.Thread, device);",
              "    if (WkPlat31IsWindows95()) { WkObjectReference(device); WkSchedSetDeviceToVerify(irp->Tail.Overlay.Thread, device); }",
              "vmm_hio_test.c", flags, helpers=helpers, failure="blocksOut == baseline")
        data_case(directory)
        data_resolver_case(directory)
        data_case(directory, "host/hload.c",
                  "            *iat = (ULONG)(ULONG_PTR)address;\n        }",
                  "            *iat = (ULONG)(ULONG_PTR)address + 4;\n        }",
                  "image.iat[0] == (ULONG)(ULONG_PTR)&hostHighestUserAddress")
        data_case(directory, "host/hxpdata.h",
                  "hostUserProbeAddress = 0x7fff0000",
                  "hostUserProbeAddress = 0x7ffeffff",
                  "hostUserProbeAddress == 0x7fff0000UL")
    print("wdxp_step10_alter: NT debugger fallback/native, VMM processor cells and Win95 address limits passed")
    print("wdxp_step10_alter: malformed deny ACE, leaked verify reference, shifted IAT and old probe boundary caught")


if __name__ == "__main__":
    selftest()
