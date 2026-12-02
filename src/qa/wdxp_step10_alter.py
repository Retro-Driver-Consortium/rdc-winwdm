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


def data_case(directory, path=None, before=None, after=None, assertion=None):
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
    subprocess.run([*CC, *FLAGS, "-m32", "-I" + str(SRC / "host"), "-I" + str(SRC / "kernel"),
                    str(directory / "qa/avstream_bind_test.c"), "-o", str(probe)],
                   check=True)
    run = subprocess.run([str(probe), "data"], cwd=directory, capture_output=True, text=True)
    if path:
        assert run.returncode == -signal.SIGABRT and assertion in run.stderr, run
    else:
        run.check_returncode()


def data_resolver_case(directory):
    # Compile the production data paths with the native query under fixture control.
    host = (SRC / "host/hexport.c").read_text(encoding="ascii")
    kernel = (SRC / "host/hkernel.c").read_text(encoding="ascii")
    vmm = (SRC / "kernel/vxd_loader.c").read_text(encoding="ascii")
    fallback = re.search(r"static BOOLEAN hostDebuggerEnabled[^;]*;", kernel).group()
    table = re.search(r"const WH_EXPORT WhXpDataFallback\[\] = \{.*?\n\};", kernel, re.S).group()
    nt_data = body(host, "WhResolveImport").split('    if (!WhStrICmp(module, "ntoskrnl.exe"))', 1)[0]
    vmm_data = body(vmm, "WkLoaderLookup").split("    {\n        ULONG vmmVersion", 1)[0]
    probe = directory / "resolvers.c"
    probe.write_text(r"""
#include <assert.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <strings.h>
#include "wdxpdata.h"
typedef unsigned char BOOLEAN;
typedef uint32_t ULONG;
typedef void *PVOID;
#define FALSE 0
#include "hxpdata.h"

typedef struct { const char *Name; PVOID Address; } WH_EXPORT;
#define E(name, address) { name, (PVOID)(address) }
""" + fallback + "\n" + table + r"""
static BOOLEAN nativeDebugger = 1;
static unsigned calls, nativeAvailable;
#define WhStrICmp strcasecmp
static PVOID WhSystemData(const char *name, unsigned bytes)
{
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
static int lower(int c)
{""" + body(vmm, "lower") + """}
static int same(const char *a, const char *b)
{""" + body(vmm, "same") + """}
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
    const BOOLEAN *cell = nt("ntoskrnl.exe", "KdDebuggerEnabled");
    assert(calls == 1 && cell == &hostDebuggerEnabled && !*cell);
    assert(nt("ntoskrnl.exe", "KdDebuggerEnabled") == cell && calls == 2);
    nativeAvailable = 1;
    assert(nt("ntoskrnl.exe", "KdDebuggerEnabled") == &nativeDebugger && calls == 3);
    assert(win95("ntoskrnl.exe", "KeNumberProcessors") == &WkVxdNumberProcessors);
    assert(win95("hal.dll", "KeNumberProcessors") == &WkVxdNumberProcessors);
    assert(win95("other.dll", "KeNumberProcessors") == NULL);
    assert(win95("hal.dll", "DbgPrint") == &ordinaryRoutine);
    for (i = 0; i < sizeof(held) / sizeof(held[0]); ++i) {
        assert(win95("ntoskrnl.exe", held[i]) == NULL);
        assert(win95("hal.dll", held[i]) == NULL);
    }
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
              "if (!aceSid(ace, aceSize, 8, strict ? 8 : V_ACE_HEADER)) return 0;",
              "if ((!strict || ace[0] != 1) && !aceSid(ace, aceSize, 8, strict ? 8 : V_ACE_HEADER)) return 0;",
              "wdmrtl_test.c", [], helpers=("kernel/wdmsd.c", "host/hmathc.c"),
              failure="valid(sizeof(words), bytes) == 0")
        flags = ["-DWK_HOST_TEST", "-I" + str(SRC / "qa/vmm_hio_host"), "-I" + str(SRC / "include")]
        helpers = ("kernel/vxd_sched.c", "kernel/vxd_obj.c", "host/hmathc.c")
        check(directory, "verify ownership control", "vxd_hio.c", None, None,
              "vmm_hio_test.c", flags, helpers=helpers)
        check(directory, "retained verify device reference", "vxd_hio.c",
              "ioSetHardErrorOrVerifyDevice(PIRP irp, PDEVICE_OBJECT device) { (void)irp; (void)device; }",
              "ioSetHardErrorOrVerifyDevice(PIRP irp, PDEVICE_OBJECT device) { (void)irp; WkObjectReference(device); }",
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
    print("wdxp_step10_alter: NT debugger fallback/native and both VMM processor cell spellings passed")
    print("wdxp_step10_alter: malformed deny ACE, leaked verify reference, shifted IAT and old probe boundary caught")


if __name__ == "__main__":
    selftest()
