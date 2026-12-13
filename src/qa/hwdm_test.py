# Host wrapper tests of hwdm.c with native services modelled by hwdm_test.c.
# Copyright (c) 2026 Retro Driver Consortium.
# SPDX-License-Identifier: GPL-2.0-or-later
import os
import pathlib
import re
import sys
import subprocess
import tempfile


def wrapper_source():
    root = pathlib.Path(__file__).resolve().parents[1]
    text = (root / "host/hwdm.c").read_text()
    # Exercise the actual wrapper bodies; omit unrelated NT services.
    cache = text[text.index("static FAST_MUTEX sdMutex;"):text.index("void WkRtlPureCall")]
    mdl = text[text.index("static KSPIN_LOCK mdlLock;"):text.index("/* MmAllocatePagesForMdl, MmFreePagesFromMdl")]
    contiguous = extract(text, "#define WH_RETAG_TRIES", "/* Intel SDM vol. 2")
    contiguous += extract(text, "static BOOLEAN contiguousUnaliased",
                          "/* ------------------------------------------------------------------ */\n/* WDM 1.20's MDLs")
    dma = (root / "host/hdma.c").read_text()
    contiguous += definition(dma, "static VOID NTAPI freeCommon(")
    contiguous += definition(dma, "VOID NTAPI WhMmFreeContiguousMemory(")
    resolver = (root / "host/hexport.c").read_text()
    contiguous += extract(resolver, "static const WH_EXPORT WhEarlyContiguousOverride", "static BOOLEAN listed(")
    contiguous += "static PVOID resolveContiguous(const char *name)\n{\n    PVOID p;\n"
    contiguous += extract(resolver, "        if ((WhNtVersion == 0x0310",
                          "        /* The host's SpecifyCache blocks")
    contiguous += extract(resolver, "        /* The host's SpecifyCache blocks",
                          "        /* The fallback revert")
    contiguous += extract(resolver, '        if ((p = real("ntoskrnl.exe", name, usbdTable)))',
                          '        if ((p = real("hal.dll", name, usbdTable)))').replace(", usbdTable)", ")")
    contiguous += "    return NULL;\n}\n"
    init = text[text.index("NTSTATUS WhWdmInit(VOID)"):text.index("/* The host's load has failed")]
    assert init.index("sdInitialize();") < init.index("status = create(")
    assert "sdState" not in cache
    kernel = (root / "host/hkernel.c").read_text(encoding="ascii")
    mapping = extract(kernel, "typedef VOID (NTAPI *WH_FLUSH_TB)",
                      "static PVOID NTAPI mmGetSystemRoutineAddress(")
    reservation = ("BOOLEAN WhEditReservedPages(PVOID, ULONG, PMDL, ULONG, BOOLEAN);\n"
                   "void WhReleaseLockedReservation(PVOID, ULONG);\n")
    return cache + reservation + mdl + contiguous + mapping


def selftest():
    source = wrapper_source()
    root = pathlib.Path(__file__).resolve().parents[1]
    text = (root / "host/hwdm.c").read_text()
    rtl = (root / "host/hkernel2.c").read_text()
    guid = rtl[rtl.index("static const UCHAR guidOrder"):rtl.index("static NTSTATUS NTAPI rtlGUIDFromString")]
    resolver = (root / "host/hexport.c").read_text()
    for name, available in (("KeQueryPriorityThread", "WhPriorityAvailable"),
                            ("KeQueryRuntimeThread", "WhRuntimeAvailable"),
                            ("KeQueryActiveProcessors", "WhActiveMaskAvailable")):
        guard = f'if (sameImport(name, "{name}") && !{available}()) return NULL;'
        assert resolver.index('p = real("ntoskrnl.exe", name, usbdTable)') < resolver.index(guard)
        assert resolver.index(guard) < resolver.index("p = lookup(WhKernelFallback5, name)")
    apc = (root / "host/hio120.c").read_text()
    level = (root / "host/hload.c").read_text()
    floor = level.split("whLevelFloorImports[] = {", 1)[1].split("};", 1)[0]
    assert '"KeInitializeTimerEx"' in floor, "WDM floor requires the timer initializer"
    assert re.search(r"!WhApproximate && WhNt3RegionIsApproximate\(\).*?WH_LEVEL_10",
                     level, re.DOTALL), "Critical-region approximation requires opt-in for WDM 1.10"
    assert "{ 0x2c51c08a, 0x000ca3d3, 0x194, 4 }" in apc
    assert "{ 0x2c921d20, 0x000c519c, 0x194, 4 }" in apc
    assert "0x2c51c0ca" not in apc
    assert "{ 0x2c51c08a, 0x000ca3d3, 0x1cd }" in text
    affinity = rtl[rtl.index("void WhAffinityInit(void)"):rtl.index("/* ----------------------------------------------------------- stack limits */")]
    assert affinity.index('WhSystemData("KeActiveProcessors"') < affinity.index("if (!activeProcessors && nt)")
    for direction in ("AnsiStringToUnicode", "UnicodeStringToAnsi"):
        alias = f'if (sameImport(name, "Rtlx{direction}Size"))\n            return real("ntoskrnl.exe", "Rtl{direction}Size", usbdTable);'
        assert resolver.index('p = real("ntoskrnl.exe", name, usbdTable)') < resolver.index(alias)
    build = root / "build"
    build.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir=os.environ.get("TEMP", build)) as tmp:
        tmp = pathlib.Path(tmp)
        (tmp / "hwdm_under_test.h").write_text(source, encoding="ascii")
        binary = tmp / ("hwdm_test.exe" if os.name == "nt" else "hwdm_test")
        subprocess.run([os.environ.get("CC", "cc"), "-std=c11", "-Wall", "-Wextra", "-Werror", "-O2", "-pthread",
                        "-I" + str(tmp), str(root / "qa/hwdm_test.c"), "-o", str(binary)], check=True)
        subprocess.run([str(binary)], check=True, timeout=60)
        (tmp / "guid.c").write_text("""#include <assert.h>
#include <stdint.h>
#include <stddef.h>
#define NTAPI
#define PagedPool 1
#define STATUS_NO_MEMORY -1
#define STATUS_SUCCESS 0
typedef uint8_t UCHAR;
typedef uint16_t WCHAR, *PWCHAR;
typedef uint32_t ULONG;
typedef int32_t NTSTATUS;
typedef struct { UCHAR data[16]; } GUID;
typedef struct { uint16_t Length, MaximumLength; PWCHAR Buffer; } UNICODE_STRING, *PUNICODE_STRING;
static WCHAR storage[39];
static int fail;
static void *ExAllocatePool(int pool, unsigned bytes)
{
    assert(pool == PagedPool && bytes == sizeof(storage));
    return fail ? NULL : storage;
}
""" + guid + """
int main(void)
{
    GUID g = {{0}};
    UNICODE_STRING out = {1, 2, storage};
    fail = 1;
    assert(rtlStringFromGUID(&g, &out) == STATUS_NO_MEMORY);
    assert(out.Length == 76 && out.MaximumLength == 78 && !out.Buffer);
    fail = 0;
    assert(rtlStringFromGUID(&g, &out) == STATUS_SUCCESS);
    assert(out.Length == 76 && out.MaximumLength == 78 && out.Buffer == storage);
    assert(storage[0] == '{' && storage[37] == '}' && !storage[38]);
    return 0;
}
""")
        subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-Werror",
                        str(tmp / "guid.c"), "-o", str(binary)], check=True)
        subprocess.run([str(binary)], check=True)


def extract(text, start, end):
    return text[text.index(start):text.index(end)]


def definition(text, start):
    begin = text.index(start)
    return text[begin:text.index("\n}\n", begin) + 4]


def irp_resolver_source():
    root = pathlib.Path(__file__).resolve().parents[1]
    wdm = (root / "host/hwdm.c").read_text(encoding="ascii")
    resolver = (root / "host/hexport.c").read_text(encoding="ascii")
    assert resolver.index("p = nt3IrpOverride(name)") < resolver.index('p = real("ntoskrnl.exe", name, usbdTable)')
    print(re.search(r"^const WH_EXPORT WhNt3IrpOverride\[\] = \{.*?^\};",
                    wdm, re.MULTILINE | re.DOTALL).group())
    for name in ("lookup", "nt3IrpOverride"):
        print(re.search(r"^static PVOID " + name + r"\(.*?^\}",
                        resolver, re.MULTILINE | re.DOTALL).group())


if __name__ == "__main__":
    if sys.argv[1:] == ["--irp-resolver-source"]:
        irp_resolver_source()
    elif sys.argv[1:] == ["--wrapper-source"]:
        print(wrapper_source(), end="")
    else:
        selftest()
