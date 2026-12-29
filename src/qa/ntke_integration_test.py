# Copyright (c) 2026 Retro Driver Consortium.
# SPDX-License-Identifier: GPL-2.0-or-later
"""Check the NT host wiring shared by the legacy and WDM 6.00 paths."""
from pathlib import Path
import os
import re
import subprocess
import sys
from tempfile import TemporaryDirectory
import unittest

HOST = Path(__file__).resolve().parents[1] / "host"


def source(name, start, end):
    return (HOST / name).read_text(encoding="ascii").split(start, 1)[1].split(end, 1)[0]


RESOLVER_FIXTURE = """#include <assert.h>
#include <stddef.h>
#include <strings.h>
#include "h600pure.h"
typedef void *PVOID;
typedef int BOOLEAN;
typedef unsigned ULONG;
typedef int WH_EXPORT, WH_MODULE;
typedef struct { PVOID (*Lookup)(const char *); } WK_MODULE_HOOK;
#define FALSE 0
#define TRUE 1
#include "hpure.h"
#define WhStrICmp strcasecmp
#define sameImport(a, b) (!WhStrICmp(a, b))
#define WhLevelApproximateTable(...) NULL
#define WkXpDataSize(...) 0
#define lookup(...) NULL
#define listed(...) FALSE
#define WhSystemData(...) NULL
#define WhNt3RegionOverride(...) NULL
#define WhMutexRoutine(...) NULL
#define hostedSeExports() NULL
#define WhXpCompareExchange64() NULL
#define WhApcRoutine() NULL
#define WhLegacyTimerOverride(...) NULL
#define nt3IrpOverride(...) NULL
#define xpCreateTimer351 NULL
#define xpSetTimer351 NULL
#define WhSetHostedSystemAffinityThread NULL
#define WhLookupApproximate(...) NULL
#define WhPriorityAvailable() FALSE
#define WhRuntimeAvailable() FALSE
#define WhActiveMaskAvailable() FALSE
#define WhProcessProbeAvailable() FALSE
#define WhCustomAvailable() FALSE
#define WhNt31ZoneRoutine() NULL
#define WhNativeReleaseResourceLite() NULL
#define WhNt31ZwWait() ((PVOID)0)
#define WhInterlockedSupported() TRUE
#define WhMmFreeContiguousMemory NULL
#define WhNt4SuiteRoutine() NULL
#define WhXpVersionFallback() NULL
#define WhLegacyTimerInitializer() NULL
#define WhLegacySecurityRoutine(...) NULL
#define WhXpDecrementLongFallback() NULL
#define WhXpConditionMask() NULL
#define WhXpVerifyVersionFallback() NULL
#define WhXpRaiseLookup(...) NULL
#define WhRaiseRoutine() NULL
#define WhXpSListLookup(name, beforeNative, address) ((void)(name), (void)(beforeNative), (void)(address), FALSE)
#define WhXpPulseEvent() NULL
#define WhNpxTimerLookup(name) ((void)(name), NULL)
#define WhFlushQueuedDpcsRoutine() NULL
#define WhSingleTargetDpc() NULL
#define WhHookedModule(...) NULL
#define WhFindModule(...) NULL
#define WhFindDependency(...) NULL
#define WkWmiLookup(...) NULL
#define WhModuleExportForLink(...) NULL
#define findApproximate(name, level) ((void)(name), NULL)
#define WhTimerAvailable() FALSE
#define WhXpNt4RangeFallback() NULL
#define WhXpOemTagFallback() NULL
#define WhXpIdentityLookup(...) NULL
#define WhXpNt31ProductLookup() NULL
#define WhXpFrameLookup() NULL
#define WhXpSessionView(...) NULL
#define WhMapVideoDisplay NULL
#define WhUnlockResidentImageSection NULL
#define WhAllocatePriorityPool NULL
#define WhReportResourceForDetection NULL
#define WhAssignLegacyResources NULL
#define WhAssignLegacySlot NULL
enum WH_SECURITY_PROVIDER { WhSecurityUnavailable, WhSecurityNative, WhSecurityZwCopy, WhSecurityNtCopy };
static enum WH_SECURITY_PROVIDER WhSecurityProvider(int get, int release, int open, int zwQuery,
    int ntQuery, int previousMode, int earlyOptIn)
{
    (void)get; (void)release; (void)open; (void)zwQuery; (void)ntQuery; (void)previousMode; (void)earlyOptIn;
    return WhSecurityUnavailable;
}
static int WhApproximate;
static int WhApproximate600 = TRUE, WhSystemLevel = WH_LEVEL_600, WhNtVersion = 0x0400;
static int systemExports = TRUE, nativeLoad, nativeUnload, nativeShared;
#include "hres16.h"
static ULONG whIsResourceAcquiredShared16(PVOID resource) { (void)resource; return 0; }
static void WhLoadKmdfDriver(void) {}
static void WhUnloadKmdfDriver(void) {}
static PVOID real(const char *module, const char *name, BOOLEAN usbdTable)
{
    (void)usbdTable;
    if (!systemExports || WhStrICmp(module, "ntoskrnl.exe")) return NULL;
    if (!WhStrICmp(name, "ExIsResourceAcquiredSharedLite")) return &nativeShared;
    if (!WhStrICmp(name, "ZwLoadDriver")) return &nativeLoad;
    if (!WhStrICmp(name, "ZwUnloadDriver")) return &nativeUnload;
    return NULL;
}
static PVOID WhSystemRoutine(const char *name)
{
    return real("ntoskrnl.exe", name, FALSE);
}
"""


class Integration(unittest.TestCase):
    def test_registry_identity(self):
        body = source("hregaccess.h", "static NTSTATUS ntRegDeleteWalkValue", "#endif")
        self.assertIn("object != expected", body)
        self.assertIn("STATUS_INVALID_HANDLE", body)
        self.assertIn("deleteValue.Object = expected", body)

    def test_registry_pool(self):
        body = source("hregaccess.h", "static NTSTATUS ntRegChange(", "static NTSTATUS ntRegDeleteInSystem")
        self.assertIn("regPassivePool()", body)

    def test_version_dispatch(self):
        body = source("hkernel2.c", "static NTSTATUS NTAPI whRtlVerifyVersionInfo", "PVOID WhXpConditionMask")
        self.assertNotIn("<" * 7, body)
        self.assertLess(body.index("WhVersionCheck"), body.index("Wh600VerifyVersion"))
        self.assertNotIn("wanted->", body)

    def test_own_route_host_table(self):
        # Record 0101, section 9: on the own route the mapped WDFLDR.SYS gets
        # the host's table after DllInitialize and before its exports are
        # published, so its library never goes through ZwLoadDriver.
        load = source("hload.c", "static NTSTATUS loadDependency(", "static const char *importString(")
        self.assertLess(load.index("callDllInitOnPath(init, service)"),
                        load.index("giveOwnHostTable(m)"))
        self.assertLess(load.index("giveOwnHostTable(m)"), load.index("m->Pinned = TRUE"))
        self.assertIn("if (NT_SUCCESS(status) && service == &privatePath) status = giveOwnHostTable(m);",
                      load)
        table = source("hload.c", "static NTSTATUS giveOwnHostTable(WH_MODULE *m)", "\n}\n")
        self.assertIn('"WdfLdrQueryInterface"', table)
        self.assertIn("table.Host.LoadImage = WhKmdfOwnLoadImage;", table)
        self.assertIn("table.Host.UnloadImage = NULL;", table)
        self.assertIn("WhHostOutsideBegin()", table)

    def test_own_route_host_table_call(self):
        # Run giveOwnHostTable against a fake WdfLdrQueryInterface export.
        hload = (HOST / "hload.c").read_text(encoding="ascii")
        start = hload.index("typedef NTSTATUS (NTAPI *WDFLDR_QUERY)")
        body = hload[start:hload.index("#endif", start)]
        fixture = """#include <assert.h>
#include <string.h>
typedef long NTSTATUS;
typedef int BOOLEAN;
typedef void *PVOID;
typedef unsigned long ULONG;
typedef unsigned short USHORT;
typedef struct { unsigned int Data1; unsigned short Data2, Data3; unsigned char Data4[8]; } GUID;
typedef struct { USHORT Length, MaximumLength; void *Buffer; } UNICODE_STRING, *PUNICODE_STRING;
typedef struct WH_MODULE WH_MODULE;
#define NTAPI
#define VOID void
#define FALSE 0
#define STATUS_SUCCESS ((NTSTATUS)0)
#define STATUS_PROCEDURE_NOT_FOUND ((NTSTATUS)0xC000007AL)
#define __try
#define __finally
#include "../include/wkwdfldr.h"
static int exported = 1, queries, outside, outsideAtQuery;
static NTSTATUS answer;
static WK_WDFLDR_HOST_INTERFACE seen;
static NTSTATUS NTAPI WhKmdfOwnLoadImage(PUNICODE_STRING service, PVOID *handle)
{
    (void)service; (void)handle;
    return STATUS_SUCCESS;
}
static NTSTATUS NTAPI fakeQuery(PWK_WDFLDR_HOST_INTERFACE table)
{
    ++queries;
    outsideAtQuery = outside;
    seen = *table;
    return answer;
}
static PVOID WhModuleExport(WH_MODULE *m, const char *name, USHORT ordinal, BOOLEAN byOrdinal)
{
    assert(m == (WH_MODULE *)&exported && !ordinal && !byOrdinal);
    return exported && !strcmp(name, "WdfLdrQueryInterface") ? (PVOID)fakeQuery : NULL;
}
static BOOLEAN WhHostOutsideBegin(void) { ++outside; return 1; }
static void WhHostOutsideEnd(BOOLEAN marked) { assert(marked); --outside; }
static void WhLog(const char *format, ...) { (void)format; }
"""
        cases = """
int main(void)
{
    static const GUID type = WK_WDFLDR_HOST_GUID_INIT;
    WH_MODULE *m = (WH_MODULE *)&exported;
    assert(giveOwnHostTable(m) == STATUS_SUCCESS && queries == 1 && outsideAtQuery == 1 && !outside);
    assert(!memcmp(seen.InterfaceType, &type, sizeof(type)));
    assert(seen.InterfaceSize == sizeof(WK_WDFLDR_HOST_INTERFACE));
    assert(seen.Host.LoadImage == WhKmdfOwnLoadImage && seen.Host.UnloadImage == NULL);
    answer = (NTSTATUS)0xC0000010L;
    assert(giveOwnHostTable(m) == answer && queries == 2 && !outside);
    exported = 0;
    assert(giveOwnHostTable(m) == STATUS_PROCEDURE_NOT_FOUND && queries == 2 && !outside);
    return 0;
}
"""
        with TemporaryDirectory() as tmp:
            code = Path(tmp) / "table.c"
            binary = Path(tmp) / "table"
            code.write_text(fixture + body + cases, encoding="ascii")
            subprocess.run(["cc", "-std=c99", "-Wall", "-Wextra", "-Werror", "-fshort-wchar",
                            "-I", str(HOST), str(code), "-o", str(binary)], check=True)
            subprocess.run([str(binary)], check=True)

    def test_kmdf_library_version_lookup(self):
        # The verified library's lookup answers RtlGetVersion where the
        # hosted lookup has none (NT 3.1 to 4.0 below 6.00), nothing else.
        hload = (HOST / "hload.c").read_text(encoding="ascii")
        start = hload.index("static PVOID NTAPI kmdfLibrarySystemRoutine(")
        body = hload[start:hload.index("\n}\n", start) + 3]
        self.assertIn("address = (PVOID)kmdfLibrarySystemRoutine;", hload)
        fixture = """#include <assert.h>
#include <string.h>
typedef void *PVOID;
typedef unsigned long ULONG;
typedef unsigned short WCHAR;
typedef struct { unsigned short Length, MaximumLength; WCHAR *Buffer; } UNICODE_STRING, *PUNICODE_STRING;
#define NTAPI
#define RtlCompareMemory(a, b, n) (memcmp(a, b, n) ? 0 : (n))
static ULONG WhNtVersion = 0x0400;
static int hostedAnswer, provider, other, target;
static int WhRtlGetVersion600(void) { return 0; }
static PVOID kmdfTargetDpcRoutine(void) { return &target; }
static PVOID NTAPI hostedSystemRoutine(PUNICODE_STRING name)
{
    (void)name;
    return hostedAnswer ? (PVOID)&other : NULL;
}
static void init(UNICODE_STRING *s, const WCHAR *text)
{
    unsigned n = 0;
    while (text[n]) ++n;
    s->Buffer = (WCHAR *)text;
    s->Length = s->MaximumLength = (unsigned short)(n * 2);
}
"""
        cases = """
int main(void)
{
    UNICODE_STRING s;
    (void)provider;
    init(&s, L"RtlGetVersion");
    assert(kmdfLibrarySystemRoutine(&s) == (PVOID)WhRtlGetVersion600);
    hostedAnswer = 1;
    assert(kmdfLibrarySystemRoutine(&s) == (PVOID)&other);
    hostedAnswer = 0;
    init(&s, L"rtlGetVersion");
    assert(!kmdfLibrarySystemRoutine(&s));
    init(&s, L"RtlGetVersionX");
    assert(!kmdfLibrarySystemRoutine(&s));
    init(&s, L"PoGetSystemWake");
    assert(!kmdfLibrarySystemRoutine(&s));
    assert(!kmdfLibrarySystemRoutine(NULL));
    /* KeSetTargetProcessorDpc: the library's own answer, before any other. */
    hostedAnswer = 1;
    init(&s, L"KeSetTargetProcessorDpc");
    assert(kmdfLibrarySystemRoutine(&s) == (PVOID)&target);
    init(&s, L"KeSetTargetProcessorDpcEx");
    assert(kmdfLibrarySystemRoutine(&s) == (PVOID)&other);
    hostedAnswer = 0;
    init(&s, L"RtlGetVersion");
    WhNtVersion = 0x0500;
    assert(!kmdfLibrarySystemRoutine(&s));
    init(&s, L"KeSetTargetProcessorDpc");
    assert(!kmdfLibrarySystemRoutine(&s));
    return 0;
}
"""
        with TemporaryDirectory() as tmp:
            code = Path(tmp) / "lookup.c"
            binary = Path(tmp) / "lookup"
            code.write_text(fixture + body + cases, encoding="ascii")
            subprocess.run(["cc", "-std=c99", "-Wall", "-Wextra", "-Werror", "-fshort-wchar",
                            str(code), "-o", str(binary)], check=True)
            subprocess.run([str(binary)], check=True)

    def test_uuid_init_order(self):
        init = source("hwdm.c", "NTSTATUS WhWdmInit(VOID)", "/* The host's load has failed")
        self.assertIn("    WhUuidInitialize();", init)
        self.assertLess(init.index("    WhIo120Init("), init.index("    WhUuidInitialize();"))

    def test_uuid_serialization(self):
        kernel = (HOST / "hkernel2.c").read_text(encoding="ascii")
        self.assertTrue('E("ExUuidCreate", exUuidCreate)' in kernel, "NT UUID fallback is absent")
        self.assertIn("static int uuidSequence(", kernel)
        start = kernel.index("/* ExUuidCreate on NT ")
        end = kernel.index("\nstatic LONGLONG FASTCALL compareExchange64(", start)
        with TemporaryDirectory() as directory:
            fixture = Path(directory) / "uuid.c"
            fixture.write_text('#include "ntke_uuid_test.h"\n' + kernel[start:end] +
                               '\nint main(void) { return testUuid(exUuidCreate); }\n', encoding="ascii")
            executable = fixture.with_suffix(".exe")
            src = HOST.parent
            cc = os.environ.get("CC", "cc").split()
            subprocess.run([*cc, "-m32", "-std=c11", "-Wall", "-Wextra", "-Werror", "-pthread",
                            "-I" + str(src / "qa"), "-I" + str(HOST),
                            str(fixture), str(src / "kernel/wdmrtl.c"),
                            str(src / "host/hmathc.c"), "-o", str(executable)], check=True)
            subprocess.run([str(executable)], check=True, timeout=5)

    def test_kmdf_resolver_bindings(self):
        bindings = (HOST / "hexport.c").read_text(encoding="ascii")
        resolver = bindings[bindings.index("static BOOLEAN fastMutexFallbackAllowed("):]
        # Compile the resolver and its public entry points with fake providers.
        # Only the kernel's service exports can be present in this fixture.

        cases = """
static void check(const char *name, PVOID kernel, PVOID hal)
{
    assert(WhResolveImportForLink("ntoskrnl.exe", name, FALSE) == kernel);
    assert(WhResolveHostedRoutine(name) == kernel);
    assert(WhResolveImportForLink("hal.dll", name, FALSE) == hal);
}
int main(void)
{
    check("ZwLoadDriver", (PVOID)WhLoadKmdfDriver, NULL);
    check("ZwUnloadDriver", (PVOID)WhUnloadKmdfDriver, NULL);
    systemExports = FALSE;
    check("ZwLoadDriver", (PVOID)WhLoadKmdfDriver, NULL);
    check("ZwUnloadDriver", (PVOID)WhUnloadKmdfDriver, NULL);
    systemExports = TRUE;
    WhSystemLevel = 0x120;
    /* The name-only resolver still supplies wrappers on older NT.
     * The image linker can rebind these imports using the client name. */
    check("ZwLoadDriver", (PVOID)WhLoadKmdfDriver, &nativeLoad);
    check("ZwUnloadDriver", (PVOID)WhUnloadKmdfDriver, &nativeUnload);
    WhNtVersion = 0x0310;
    check("ZwLoadDriver", (PVOID)WhLoadKmdfDriver, &nativeLoad);
    WhNtVersion = 0x0500;
    check("ZwLoadDriver", &nativeLoad, &nativeLoad);
    check("ZwUnloadDriver", &nativeUnload, &nativeUnload);
    WhNtVersion = 0x0400;
    assert(WhResolveImportForLink("ntoskrnl.exe", "ExIsResourceAcquiredSharedLite", FALSE) == (PVOID)whIsResourceAcquiredShared16);
    WhNtVersion = 0x0310;
    assert(WhResolveImportForLink("ntoskrnl.exe", "ExIsResourceAcquiredSharedLite", FALSE) != (PVOID)whIsResourceAcquiredShared16);
    WhNtVersion = 0x0500;
    assert(WhResolveImportForLink("ntoskrnl.exe", "ExIsResourceAcquiredSharedLite", FALSE) == &nativeShared);
    WhNtVersion = 0x0400;
    return 0;
}
"""
        with TemporaryDirectory() as tmp:
            code = Path(tmp) / "resolver.c"
            binary = Path(tmp) / "resolver"
            code.write_text(RESOLVER_FIXTURE + resolver + cases, encoding="ascii")
            subprocess.run(["cc", "-std=c99", "-Wall", "-Wextra", "-Werror",
                            "-I", str(HOST), str(code), "-o", str(binary)], check=True)
            subprocess.run([str(binary)], check=True)

    def test_kmdf_client_import_bindings(self):
        bindings = (HOST / "hexport.c").read_text(encoding="ascii")
        resolver = bindings[bindings.index("static BOOLEAN fastMutexFallbackAllowed("):]
        setup = source("hload.c", "    BOOLEAN versionScope =", "    PUCHAR base = module->Base;")
        rebind = source("hload.c", "                    address = WhLevelRoutine(module->Level);\n",
                        "                if (versionScope &&")
        fixture = """
static PVOID WhDirectKernelRoutine(const char *name)
{
    return real("ntoskrnl.exe", name, FALSE);
}

static PVOID bind(const char *imageName, const char *dll, const char *name)
{
    struct { const char *Name; } image = {imageName}, *module = &image;
    WH_MODULE *target = NULL;
    PVOID address = WhResolveImportForLink(dll, name, FALSE);
    BOOLEAN versionScope =""" + setup + """
    (void)versionScope;
""" + rebind + """
    return address;
}

static void check(const char *image, PVOID load, PVOID unload)
{
    assert(bind(image, "ntoskrnl.exe", "ZwLoadDriver") == load);
    assert(bind(image, "ntoskrnl.exe", "ZwUnloadDriver") == unload);
}

int main(void)
{
    const int legacy[] = {0x0310, 0x0350, 0x0351, 0x0400};
    const int newer[] = {0x0500, 0x0501, 0x0600};
    PVOID wrappedLoad = (PVOID)WhLoadKmdfDriver, wrappedUnload = (PVOID)WhUnloadKmdfDriver;
    unsigned i;
    for (i = 0; i < sizeof(legacy) / sizeof(legacy[0]); ++i) {
        WhNtVersion = legacy[i];
        WhSystemLevel = 0x120;
        systemExports = TRUE;
        check("rdcumsc.sys", &nativeLoad, &nativeUnload);
        check("wdf01000.sys", &nativeLoad, &nativeUnload);
        check("WdFLdR.SyS", wrappedLoad, wrappedUnload);
        assert(bind("rdcumsc.sys", "hal.dll", "ZwLoadDriver") == &nativeLoad);

        systemExports = FALSE;
        check("rdcumsc.sys", wrappedLoad, wrappedUnload);

        systemExports = TRUE;
        WhSystemLevel = WH_LEVEL_600;
        check("rdcumsc.sys", wrappedLoad, wrappedUnload);
        check("wdfldr.sys", wrappedLoad, wrappedUnload);
    }
    for (i = 0; i < sizeof(newer) / sizeof(newer[0]); ++i) {
        WhNtVersion = newer[i];
        WhSystemLevel = 0x120;
        check("rdcumsc.sys", &nativeLoad, &nativeUnload);
        check("wdfldr.sys", &nativeLoad, &nativeUnload);

        WhSystemLevel = WH_LEVEL_600;
        check("rdcumsc.sys", wrappedLoad, wrappedUnload);
        check("wdfldr.sys", wrappedLoad, wrappedUnload);
    }
    return 0;
}
"""
        with TemporaryDirectory() as tmp:
            code = Path(tmp) / "bindings.c"
            binary = Path(tmp) / "bindings"
            code.write_text(RESOLVER_FIXTURE + resolver + fixture, encoding="ascii")
            subprocess.run(["cc", "-std=c99", "-Wall", "-Wextra", "-Werror",
                            "-I", str(HOST), str(code), "-o", str(binary)], check=True)
            subprocess.run([str(binary)], check=True)

    def test_scheduling_resolver_bindings(self):
        bindings = (HOST / "hexport.c").read_text(encoding="ascii")
        resolver = bindings[bindings.index("static BOOLEAN fastMutexFallbackAllowed("):]
        # Reuse the resolver fixture, with the real scheduling selectors and
        # synthetic native exports and topology. A base tree lacks the two
        # selectors, so its resolver is still executable and fails by result.
        context = RESOLVER_FIXTURE
        context = context.replace("#define WhXpPulseEvent() NULL\n", "").replace(
            "#define WhFlushQueuedDpcsRoutine() NULL\n", "")
        context = context.replace("static void WhLoadKmdfDriver", """
static int nativePulse, nativeFlush, pulseExport, flushExport, targetable;
static int pulseFallback, flushFallback;
static unsigned long processors;
static void WhLoadKmdfDriver""")
        context = context.replace('    if (!WhStrICmp(name, "ZwLoadDriver"))',
            """    if (!WhStrICmp(name, "KePulseEvent") && nativePulse) return &pulseExport;
    if (!WhStrICmp(name, "KeFlushQueuedDpcs") && nativeFlush) return &flushExport;
    if (!WhStrICmp(name, "ZwLoadDriver"))""")
        context += """
#define kePulseEventEarly (&pulseFallback)
#define keFlushQueuedDpcs (&flushFallback)
#define WhWdm600MaySupplyExport(requirement, name) Wh600MaySupplyExport( \
    requirement, Wh600FlushMask(processors, targetable), WH600_APC_UNAVAILABLE)
"""
        for file, name, return_type in (
                ("hdispatcher.h", "WhPulseEventHosted", "static __inline int"),
                ("hkernel2.c", "WhXpPulseEvent", "PVOID"),
                ("hwdm600.c", "WhFlushQueuedDpcsRoutine", "PVOID")):
            path = HOST / file
            text = path.read_text(encoding="ascii") if path.exists() else ""
            start = return_type + " " + name + "("
            if start in text:
                context += start + text.split(start, 1)[1].split("\n}", 1)[0] + "\n}\n"

        cases = """
#include <stdio.h>
static int failures;
static void check(const char *name, PVOID expected)
{
    if (WhResolveImportForLink("ntoskrnl.exe", name, FALSE) != expected ||
        WhResolveHostedRoutine(name) != expected) {
        printf("FAIL %s: NT %x level %x mask %lx targetable %d\\n",
               name, WhNtVersion, WhSystemLevel, processors, targetable);
        ++failures;
    }
}
int main(void)
{
    const int versions[] = {0x0310, 0x0350, 0x0351, 0x0400};
    unsigned i;
    WhApproximate600 = FALSE;
    WhSystemLevel = 0x110;
    for (i = 0; i < sizeof(versions) / sizeof(versions[0]); ++i) {
        WhNtVersion = versions[i];
        targetable = i >= 2;
        nativePulse = nativeFlush = FALSE;
        processors = 0;
        check("KePulseEvent", i < 2 ? &pulseFallback : NULL);
        check("KeFlushQueuedDpcs", NULL);
        processors = 1;
        check("KeFlushQueuedDpcs", &flushFallback);
        processors = 3;
        check("KeFlushQueuedDpcs", targetable ? &flushFallback : NULL);
        nativePulse = nativeFlush = TRUE;
        processors = 0;
        check("KePulseEvent", &pulseExport);
        check("KeFlushQueuedDpcs", &flushExport);
    }
    /* The same processor gate applies at the optional tier. */
    WhApproximate600 = TRUE;
    WhSystemLevel = WH_LEVEL_600;
    WhNtVersion = 0x0350;
    nativePulse = nativeFlush = targetable = FALSE;
    processors = 3;
    check("KePulseEvent", &pulseFallback);
    check("KeFlushQueuedDpcs", NULL);
    processors = 1;
    check("KeFlushQueuedDpcs", &flushFallback);
    return failures != 0;
}
"""
        with TemporaryDirectory() as tmp:
            code = Path(tmp) / "scheduling.c"
            binary = Path(tmp) / "scheduling"
            code.write_text(context + resolver + cases, encoding="ascii")
            subprocess.run(["cc", "-std=c99", "-Wall", "-Wextra", "-Werror",
                            "-I", str(HOST), str(code), "-o", str(binary)], check=True)
            subprocess.run([str(binary)], check=True)

    def test_unsupported_cpu_startup(self):
        entry = source("hmain.c", "NTSTATUS NTAPI DriverEntry(", "    KeInitializeEvent(&hostNewLock")
        self.assertLess(entry.index("hostEventInit(registryPath);"), entry.index("if (!WhInterlockedInit())"))
        refusal = entry.split("if (!WhInterlockedInit()) {", 1)[1].split("}", 1)[0]
        self.assertRegex(refusal, r"status = STATUS_NOT_SUPPORTED;\s*"
                                  r"WkEvLogEvent\(WK_EVLOG_HOST, WK_EVLOG_FAIL, WK_EVLOG_ERROR, 1, "
                                  r"\(ULONG\)status, 0, 0, 0\);\s*return status;")

    def test_level_gates(self):
        body = source("hload.c", "implementedLevel = WhLevelImplemented", "WhSystemLevel =")
        self.assertLess(body.index("WH_LEVEL_NONE"), body.index("WhApproximate600 ="))
        self.assertLess(body.index("WH_LEVEL_110;"), body.index("WhApproximate600 ="))
        self.assertLess(body.index("WhNt3RegionIsApproximate()"), body.index("WhApproximate600 ="))
        gates = "implementedLevel = WhLevelImplemented" + body.split("    capValue =", 1)[0]
        declarations = """#include <assert.h>
#define WH_LEVEL_NONE 0u
#define WH_LEVEL_10 0x100u
#define WH_LEVEL_110 0x110u
#define WH_LEVEL_120 0x120u
#define WH_LEVEL_600 0x600u
enum { whLevelFloorImports = 1, whLevel110Imports = 2, whLevel120Imports = 4 };
static unsigned implementedLevel, WhApproximate600, WhApproximate, imports, region;
static unsigned WhLevelImplemented(unsigned option)
{ return option == 2 ? WH_LEVEL_600 : option == 1 ? WH_LEVEL_120 : WH_LEVEL_110; }
static unsigned levelImportsPresent(unsigned names) { return imports & names; }
static unsigned WhNt3RegionIsApproximate(void) { return region; }
#define WhLog(...) ((void)0)
static void check(unsigned requested, unsigned present, unsigned approximateRegion,
                  unsigned expected)
{
    WhApproximate = requested != 0;
    imports = present;
    region = approximateRegion;
"""
        cases = """
    assert(implementedLevel == expected);
    assert(WhApproximate600 == (expected == WH_LEVEL_600));
}
int main(void)
{
    check(2, 7, 0, WH_LEVEL_600);
    check(2, 7, 1, WH_LEVEL_600);
    check(2, 3, 0, WH_LEVEL_110);
    check(2, 5, 0, WH_LEVEL_10);
    check(2, 6, 0, WH_LEVEL_NONE);
    check(0, 7, 1, WH_LEVEL_10);
    return 0;
}
"""
        with TemporaryDirectory() as tmp:
            code = Path(tmp) / "gates.c"
            binary = Path(tmp) / "gates"
            code.write_text(declarations + gates + cases, encoding="ascii")
            subprocess.run(["cc", "-std=c99", "-Wall", "-Wextra", "-Werror",
                            str(code), "-o", str(binary)], check=True)
            subprocess.run([str(binary)], check=True)


def read_source(path, revision):
    if revision:
        root = HOST.parents[1]
        gitfile = root / ".git"
        # A Windows worktree can be built from WSL without rewriting its gitfile.
        windows_worktree = gitfile.is_file() and re.match(
            r"gitdir: [A-Za-z]:[/\\\\]", gitfile.read_text(encoding="ascii"))
        git = "git.exe" if os.name != "nt" and windows_worktree else "git"
        return subprocess.check_output(
            [git, "show", f"{revision}:{path.relative_to(root).as_posix()}"],
            cwd=root, encoding="ascii",
        )
    return path.read_text(encoding="ascii")


# GCC cleanup handlers run on both normal exits and a foreign exception
# with -fexceptions. Keep the extracted MSVC exception filters in the
# existing fake kernel and translate only the finally scopes.
def translate_finally(body):
    tokens = list(re.finditer(
        r'//[^\n]*|/\*[\s\S]*?\*/|"(?:\\.|[^"\\])*"|'
        r"'(?:\\.|[^'\\])*'|\b__(?:try|finally|leave)\b|[{}]", body))
    stack, closes = [], {}
    for i, token in enumerate(tokens):
        if token[0] == "{":
            stack.append(i)
        elif token[0] == "}" and stack:
            closes[stack.pop()] = i

    def render(start, end, first, leave=None):
        parts = []
        i = first
        while i < len(tokens) and tokens[i].start() < end:
            token = tokens[i]
            if token[0] == "__leave":
                assert leave is not None
                parts.extend((body[start:token.start()], f"goto {leave}"))
                start = token.end()
            if token[0] == "__try" and tokens[i + 1][0] == "{":
                close = closes[i + 1]
                if close + 1 < len(tokens) and tokens[close + 1][0] == "__finally":
                    last = closes[close + 2]
                    handler = f"cleanup_{i}"
                    label = f"leave_{i}"
                    protected = render(tokens[i + 1].end(), tokens[close].start(), i + 2, label)
                    cleanup = render(tokens[close + 2].end(), tokens[last].start(), close + 3, leave)
                    parts.extend((body[start:token.start()], "{\n",
                                  f"void {handler}(int *unused) {{ (void)unused; {cleanup} }}\n",
                                  f"int guard_{i} __attribute__((cleanup({handler}), unused)) = 0;\n",
                                  protected,
                                  f"\n{label}: ;\n" if f"goto {label}" in protected else "",
                                  "}"))
                    start = tokens[last].end()
                    i = last
            i += 1
        return "".join(parts) + body[start:end]

    return render(0, len(body), 0)


def test_system_dispatch(revision=None, unguarded=False):
    def read(name):
        return read_source(HOST / name, revision)

    main = read("hmain.c")
    registry = read("hreg.c")
    bindings = read("hexport.c")
    access = read("hregaccess.h")
    factory = "static void systemFactoryInit" in main
    start = "/* The System factory" if factory else "/* A dedicated thread"
    helper = main[main.index(start):main.index("static NTSTATUS unloadHostedService")]
    if factory:
        helper = '#include "hsysthread.h"\n' + helper
        if "static void systemReserveShutdown" in helper:
            helper = "#define HAVE_RESERVED_SHUTDOWN 1\n" + helper
        hooks = registry.split('#include "../kernel/wdmregcb.h"', 1)[1].split("#define regNotify", 1)[0]
        hooks = hooks.replace("typedef NTSTATUS (NTAPI *QUERY_NAME)(PVOID, PVOID, ULONG, PULONG);", "") + "\n"
    else:
        helper += "static void systemFactoryInit(void) {}\n"
        hooks = "#define regNotifyFromWrapper regNotify\ntypedef FAKE_TOKEN_USER WH_TOKEN_USER;\n"
    token_marker = "/* The 2000 DDK ntifs.h" if factory else "/* TOKEN_USER from ntifs.h"
    token = registry[registry.index(token_marker):registry.index("static POBJECT_TYPE ntRegKeyType")]
    token = token.split("#define regUserRoot", 1)[0]
    version = bindings.split('        if (!WhStrICmp(name, "RtlVerifyVersionInfo"))', 1)[1]
    version = version.split("        if ((p = lookup(WhFileFallback", 1)[0]
    version = ('static void *verifyBinding(const char *name, const void *approximate) {\n'
               '    if (!WhStrICmp(name, "RtlVerifyVersionInfo"))' + version + '    return NULL;\n}\n')
    guarded = "static ULONG hostLockOutside;" in main
    def function(body, signature):
        start = body.index(signature + "\n{")
        end = body.index("\n}\n", start) + len("\n}\n")
        return body[start:end]

    lock_start = main.index("static KEVENT hostNewLock;")
    lock_end = main.index("/* The System factory" if guarded else "static PFILE_OBJECT kmdfRegistryFile", lock_start)
    locks = main[lock_start:lock_end]
    bus = read("hbus.c")
    pnp = bus[bus.index("static PKTHREAD pnpOwner;"):bus.index("static BOOLEAN anyPending")]
    if "static void pnpReleaseWake(void)" in pnp:
        pnp = "#define HAVE_PNP_WAKE 1\n" + pnp
    if "WhDeferredRelease(WH_WAIT_PNP)" in function(bus, "void WhPnpUnlock(void)"):
        pnp = "#define HAVE_PNP_RELEASE 1\n" + pnp
    if not guarded:
        locks = ("#define BASELINE_LOCKS 1\nstatic ULONG kmdfNativeUnderLock;\n"
                 "static BOOLEAN kmdfNativeBlocksRequest(void);\n" + locks +
                 "static ULONG hostLockOutside;\n"
                 "#define WhHostOutsideBegin() FALSE\n"
                 "#define WhHostOutsideEnd(marked) ((void)(marked))\n"
                 "#define WhHostOutside() FALSE\n"
                 "#define WhWaitForSingleObject KeWaitForSingleObject\n"
                 "static NTSTATUS WhWaitHostLock(PKEVENT event, BOOLEAN allowFree, BOOLEAN tryOnly)\n"
                 "{\n    LARGE_INTEGER zero = { .QuadPart = 0 };\n    (void)allowFree;\n"
                 "    return KeWaitForSingleObject(event, Executive, KernelMode, FALSE, tryOnly ? &zero : NULL);\n}\n")
    kernel = read("hkernel.c")
    entry = kernel.split("NTSTATUS WhXpRunDriverEntry(", 1)[1].split("VOID WhXpDropReinit", 1)[0]
    reinit = kernel.split("VOID WhXpFlushReinit(", 1)[1].split("static VOID NTAPI ioRegisterDriverReinitialization", 1)[0]
    inventory = bus.split("static NTSTATUS inventoryWait(void)", 1)[1].split("NTSTATUS WhControllerInventory", 1)[0]
    key_query = "NTSTATUS WhNodeKeyQuery(PVOID buffer, ULONG inputLength, ULONG capacity, ULONG_PTR *written)"
    if key_query + "\n{" in bus:
        # The node key request (record 0188) waits for the PnP lock as the
        # inventory does, then takes treeLock once, and answers after both.
        key_body = function(bus, key_query)
        steps = ["WhNodeKeyInput(", "inventoryWait()", "KeAcquireSpinLock(&treeLock", "KeReleaseSpinLock(&treeLock",
                 "__finally", "WhPnpUnlock()", "WhNodeKeyFill("]
        assert [key_body.count(step) for step in steps] == [1] * len(steps), key_body
        assert sorted(steps, key=key_body.index) == steps and "nodeByNumber" not in key_body
    hpnp = read("hpnp.c")
    if "/* A request the host waits for." in hpnp:
        irps = hpnp[hpnp.index("/* A request the host waits for."):hpnp.index("NTSTATUS WhSendRemove(")]
        if "NTSTATUS WhCallOwned(" in irps:
            irps += "#define HAVE_CALL_OWNED 1\n"
        irps += "#define HAVE_SYNC_BLOCK 1\n" + function(
            hpnp, "NTSTATUS WhSendPower(PDEVICE_OBJECT device, UCHAR minor, POWER_STATE_TYPE type, POWER_STATE state)")
        forward = "static BOOLEAN NTAPI ioForwardIrpSynchronously(PDEVICE_OBJECT device, PIRP irp)"
        kernel2 = read("hkernel2.c")
        if forward + "\n{" in kernel2:
            irps += "#define HAVE_FORWARD 1\n" + function(kernel2, forward)
    else:
        irps = hpnp.split("} WH_SYNC_IRP;", 1)[1].split("NTSTATUS WhSendRemove(", 1)[0]
        irps = "typedef struct { KEVENT Event; BOOLEAN Completed; } WH_SYNC_IRP;" + irps
        if "NTSTATUS WhSendPower(" in hpnp:
            irps += function(hpnp, "NTSTATUS WhSendPower(PDEVICE_OBJECT device, UCHAR minor, "
                             "POWER_STATE_TYPE type, POWER_STATE state)")
    usb = function(read("husb.c"), "void WhWinUsbRead(struct WH_WINUSB *w)")
    pnp_worker = function(bus, "static VOID NTAPI pnpWorker(PVOID context)")
    start_sig = ("static NTSTATUS nodeStartDispatch(WH_NODE *n, PCM_RESOURCE_LIST raw, "
                 "PCM_RESOURCE_LIST translated)")
    if start_sig + "\n{" in bus:
        pnp_worker += "#define HAVE_NODE_START_DISPATCH 1\n" + function(bus, start_sig)
    shutdown_pnp = function(bus, "void WhShutdownNonStorage(void)")
    if unguarded:
        usb = usb.replace("WhHostOutsideBegin()", "FALSE")
        helper = helper.replace("WhHostOutsideBegin()", "FALSE")
        locks = locks.replace("(!timeout || timeout->QuadPart) ? WhHostOutsideBegin() : FALSE", "FALSE")
        locks = locks.replace("BOOLEAN marked = WhHostOutsideBegin();", "BOOLEAN marked = FALSE;")
        locks = locks.replace("&& wait.QuadPart);", "&& wait.QuadPart && !current->RejectBlocking);")
        entry = entry.replace("WhHostOutsideBegin()", "FALSE")
        reinit = reinit.replace("WhHostOutsideBegin()", "FALSE")
        irps = irps.replace("WhHostOutsideBegin()", "FALSE")
        owner = "    if (WhPnpHeldByMe()) return STATUS_INVALID_DEVICE_STATE;\n"
        pnp = pnp.replace(owner, "").replace("WhWaitHostLock(&pnpMutex, FALSE, FALSE)", "pnpLockWait(NULL)")
        main = main.replace("    if (request.Kernel && WhPnpHeldByMe()) return STATUS_INVALID_DEVICE_STATE;\n", "")
    deferred_mark = "/* Start phases a boot provider's request left"
    kmdf_end = (main.index(deferred_mark) if deferred_mark in main
                else main.index("static void wakeReloads(void)\n{"))
    kmdf = main[main.index("static void kmdfRegistryWakeLoader(void)\n{"):kmdf_end]
    if "WhKmdfLiteralPath(value)" in kmdf:
        literal = function(read("hpure.h"),
                           "static __inline const unsigned short *WhKmdfLiteralPath(const unsigned short *path)")
        kmdf = literal + kmdf
    if "ImagePath has an unsupported variable" in kmdf:
        kmdf = "#define HAVE_KMDF_IMAGE_PATH_REFUSAL 1\n" + kmdf
    # The boot request's start phases, their deferral and retry, and the
    # production request body (renamed; the registry and the loader are the
    # fixture's), with the PCI pass, the node starts and the USB refresh.
    deferred = (("#define HAVE_DEFER_RECORD 1\n" if "static WH_DEFER deferred;" in main else "") +
                "#define HAVE_DEFERRED_STARTS 1\n" +
                main[main.index(deferred_mark):main.index("void WhReloadDrivers(void)\n{")]
                if deferred_mark in main else "")
    bounded = "static NTSTATUS hostNew(ULONG *loaded, const WH_SYSTEM_BOUND *bound)"
    if bounded + "\n{" in main:
        host_new = function(main, bounded)
        # The request stub passes the bound on only where the caller gives one.
        deferred = "#define HOST_NEW_BOUND 1\n" + deferred
    else:
        # Before the request had a bound: the same body, the bound unused.
        host_new = function(main, "static NTSTATUS hostNew(ULONG *loaded)").replace(
            "static NTSTATUS hostNew(ULONG *loaded)\n{", bounded + "\n{\n    (void)bound;", 1)
    for name in ("hostNew", "WhOpenKey", "ZwEnumerateKey", "ZwClose", "hostDriver", "reportAll",
                 "bootWait", "WhDriverByService"):
        host_new = re.sub(r"\b%s\(" % name, "boot%s(" % (name[0].upper() + name[1:]), host_new)
    boot = host_new
    if "NTSTATUS WhPnpStartAllBy(" in hpnp:
        probe_mark = ("/* The pending PCI pass's WINUSB answer" if "/* The pending PCI pass's WINUSB answer" in hpnp
                      else "/* The WINUSB presence probe opens a device")
        boot += hpnp[hpnp.index(probe_mark):hpnp.index("NTSTATUS WhPnpStartAllBy(")]
        boot += function(hpnp, "NTSTATUS WhPnpStartAllBy(const WH_DEADLINE *deadline)")
    elif "NTSTATUS WhPnpStartAllFor(" in hpnp:
        boot += function(hpnp, "NTSTATUS WhPnpStartAllFor(PLARGE_INTEGER timeout)")
    boot += function(hpnp, "NTSTATUS WhPnpStartAll(void)")
    usb_main = read("husb.c")
    wake_mark = "/* A zero-time try that found registration busy"
    if wake_mark not in usb_main:
        wake_mark = "/* The release of registration: a deferred"
    if wake_mark in usb_main:
        boot += ("#define HAVE_REFRESH_WAKE 1\n" + usb_main[usb_main.index(wake_mark):
                 usb_main.index("void WhUsbRefreshMatches(void)\n{")])
    elif "NTSTATUS WhUsbRefreshMatchesFor(" in usb_main:
        boot += function(usb_main, "NTSTATUS WhUsbRefreshMatchesFor(PLARGE_INTEGER timeout)")
    if "static BOOLEAN lastWinUsbKnown" in hpnp or "static WH_DEFER_ANSWER lastWinUsbAnswer" in hpnp:
        boot += "#define HAVE_WINUSB_LAST 1\n"
    if "static WH_DEFER_ANSWER lastWinUsbAnswer" in hpnp:
        boot += "#define HAVE_WINUSB_SEQ 1\n"
    if "WhAnswerProbeStart(" in hpnp:
        boot += "#define HAVE_WINUSB_PROBE 1\n"
    boot += function(usb_main, "void WhUsbRefreshMatches(void)")
    boot += function(bus, "ULONG WhNodeRetryNoDriver(void)")
    boot += function(bus, "NTSTATUS WhNodeStart(WH_NODE *n, PCM_RESOURCE_LIST raw, PCM_RESOURCE_LIST translated)")
    def request_function(signature):
        return function(main, signature)

    node_setup = main.rindex("typedef struct {", 0, main.index("} WH_NODE_REQUEST;"))
    node_end = main.index("static NTSTATUS nodeRequest(")
    dispatch = request_function("static NTSTATUS controlDispatch(PDEVICE_OBJECT device, PIRP irp)")
    tree_case = dispatch[dispatch.index("        case WH_IOCTL_TREE:"):
                         dispatch.index("        case WH_IOCTL_REMOVE:")]
    dispatch_start = dispatch[dispatch.index("    NTSTATUS status = STATUS_SUCCESS;"):
                              dispatch.index("    if (s->MajorFunction")]
    dispatch_start = dispatch_start.replace("    (void)device;\n", "")
    dispatch_end = dispatch[dispatch.index("    irp->IoStatus.Status = status;"):]
    dispatch_end = dispatch_end.replace("    IoCompleteRequest(irp, IO_NO_INCREMENT);\n", "")
    tree = ("static NTSTATUS treeDispatch(PIRP irp, ULONG out) {\n"
            "    enum { WH_IOCTL_TREE };\n"
            + dispatch_start +
            "    switch (WH_IOCTL_TREE) {\n" + tree_case + "    }\n" + dispatch_end)
    requests = (main[node_setup:node_end] + tree +
                request_function("static NTSTATUS nodeRequest(PIRP irp, PIO_STACK_LOCATION s, "
                                 "NTSTATUS (*action)(ULONG))") +
                (request_function("static NTSTATUS hostNewPnp(const WH_SYSTEM_BOUND *bound)") +
                 "#define HAVE_HOST_NEW_PNP 1\n"
                 if "static NTSTATUS hostNewPnp(const WH_SYSTEM_BOUND *bound)" in main else "") +
                request_function("static NTSTATUS hostNewInSystem(PVOID context)") +
                request_function("static NTSTATUS hostNewRequest(PIRP irp)"))
    service_open = (kernel[kernel.index("NTSTATUS WhOpenServiceKey("):
                           kernel.index("NTSTATUS WhSetValue")]
                    if "NTSTATUS WhOpenServiceKey(" in kernel else "")
    shutdown = main.split("} else if (s->MajorFunction == IRP_MJ_SHUTDOWN) {", 1)[1]
    shutdown = shutdown.split("} else if (s->MajorFunction", 1)[0]
    shutdown = re.sub(r"^ +WhConvertedKeysClose\(\);\n", "", shutdown, flags=re.MULTILINE)

    if "WhTimerResShutdown();" in shutdown:
        shutdown_mark = "#define HAVE_TIMER_SHUTDOWN 1\n"
    else:
        assert revision, "record 0183's shutdown step"      # an earlier revision has none
        shutdown_mark = ""
    shutdown = (shutdown_mark + "static NTSTATUS shutdownDispatch(void) {\n    NTSTATUS status = STATUS_SUCCESS;\n"
                + shutdown + "    return status;\n}\n")
    change = access[access.index("typedef struct {\n    PWSTR Path;"):
                    access.index("typedef struct {\n    PVOID Object;")]
    event_check = next(line for line in read("hwdm.c").splitlines()
                       if line.lstrip().startswith("CHECK(event") and "IoCreateNotificationEvent" in line)
    event_check = "return " + event_check.strip()[6:].split(', "IoCreateNotificationEvent', 1)[0] + ";\n"
    security = read("hio120.c")
    security = security[security.index("static int securityInSystem(void)"):
                        security.index("static long securityOpen")]
    with TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        for name, body in (("production", helper + hooks + token + version),
                           ("locks", locks), ("pnp-lock", pnp + "static NTSTATUS inventoryWait(void)" + inventory),
                           ("sync-irp", irps),
                           ("entry", "NTSTATUS WhXpRunDriverEntry(" + entry + "VOID WhXpFlushReinit(" + reinit),
                           ("regchange", change), ("shutdown", shutdown), ("kmdf", kmdf),
                           ("requests", requests), ("winusb", usb), ("pnp-worker", pnp_worker),
                           ("deferred", deferred), ("boot", boot),
                           ("shutdown-pnp", shutdown_pnp),
                           ("reload", request_function("void WhReloadDrivers(void)")),
                           ("service-open", service_open),
                           ("event-check", event_check), ("security", security)):
            (tmp / f"systhread-{name}.h").write_text(translate_finally(body), encoding="ascii")
        binary = tmp / "systhread"
        subprocess.run(
            ["gcc", "-std=c11", "-fexceptions", "-Wall", "-Wextra", "-Werror", "-Wno-unused-function",
             "-fshort-wchar", "-pthread", "-I", str(HOST), "-I", str(HOST.parent / "kernel"), "-I", str(tmp),
             str(Path(__file__).with_name("systhread_test.c")), "-o", str(binary)],
            check=True,
        )
        return subprocess.run([str(binary)], check=False, timeout=300).returncode


def test_wkres_grant_order(revision=None):
    probe = read_source(HOST.parent / "qa" / "wkres.c", revision)
    order = probe[probe.index("    writerFirst = writers == 1"):
                  probe.index('    info(c, INFO "at_grant')]
    declarations = """#include <stdio.h>
#define info(...) ((void)0)
#define CHECK(c, name, ok, detail) printf("%s %d %x\\n", #name, (ok) != 0, detail)
enum { Exclusive, Shared };
static void report(int mode, unsigned writers, unsigned readers)
{
    int writerFirst, readerFirst;
"""
    cases = """}
int main(void)
{
    report(Exclusive, 2, 0);
    report(Shared, 1, 3);
    report(Exclusive, 1, 3);
    report(Shared, 2, 0);
    return 0;
}
"""
    with TemporaryDirectory() as tmp:
        code = Path(tmp) / "wkres.c"
        binary = Path(tmp) / "wkres"
        code.write_text(declarations + order + cases, encoding="ascii")
        subprocess.run(["cc", "-std=c99", "-Wall", "-Wextra", "-Werror",
                        str(code), "-o", str(binary)], check=True)
        actual = subprocess.check_output([str(binary)], encoding="ascii").splitlines()
    expected = [
        "grant_order_exclusive_release 1 20000",
        "grant_order_shared_release 1 10003",
        "grant_order_exclusive_release 0 10003",
        "grant_order_shared_release 0 20000",
    ]
    failures = abs(len(actual) - len(expected))
    for got, want in zip(actual, expected):
        if got != want:
            print(f"  FAIL expected {want}, got {got}")
            failures += 1
    print(f"WKRES grant-order checks: {failures} failures")
    return failures


if __name__ == "__main__":
    baseline = sys.argv[1:2] == ["--baseline"]
    revision = sys.argv[2] if baseline and len(sys.argv) > 2 else None
    dispatch = test_system_dispatch(revision, "--unguarded" in sys.argv)
    grant_order = test_wkres_grant_order(revision)
    if baseline or "--unguarded" in sys.argv or dispatch or grant_order:
        sys.exit(bool(dispatch or grant_order))
    unittest.main(argv=[__file__])
