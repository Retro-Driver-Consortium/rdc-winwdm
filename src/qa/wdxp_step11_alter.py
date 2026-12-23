"""Detect changed open, disk alias, exception and debug contracts.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
from pathlib import Path
import subprocess
import tempfile

from wdxp_step1_alter import CC, FLAGS, SRC, check


def disk_case(directory, altered):
    stub = (SRC / "w120/wkw120stub.c").read_text(encoding="ascii")
    if altered:
        old = '    if (!address && equal(module, "ntoskrnl.exe", 1) && equal(name, "IoVolumeDeviceToDosName", 0))\n'
        assert stub.count(old) == 1
        stub = stub.replace(old, old.replace("IoVolumeDeviceToDosName", "RtlVolumeDeviceToDosName"))
    (directory / "wkw120stub.c").write_text(stub, encoding="ascii")
    test = (SRC / "qa/wkw120stub_test.c").read_text(encoding="ascii")
    (directory / "disk.c").write_text(test.replace("../w120/wkw120stub.c", "wkw120stub.c"), encoding="ascii")
    probe = directory / "disk"
    subprocess.run([*CC, *FLAGS, "-pthread", "-DWKW120_TEST", "-DWKW120_BOOLEAN_OPTIN",
                    "-I" + str(SRC / "w120"),
                    "-I" + str(SRC / "qa"), str(directory / "disk.c"), "-o", str(probe)], check=True)
    result = subprocess.run([str(probe)], capture_output=True, text=True, cwd=directory, timeout=35)
    if altered:
        assert result.returncode == 1 and 'IoVolumeDeviceToDosName", 0) == (PVOID)0x9106' in result.stdout
    else:
        result.check_returncode()


def host_raise_case(directory):
    source = (SRC / "host/hkernel2.c").read_text(encoding="ascii")
    start = source.index("typedef VOID (NTAPI *WH_RAISE_STATUS)")
    lookup = source.index("PVOID WhXpRaiseLookup(", start)
    end = source.index("\n}", lookup) + len("\n}")
    fixture = directory / "raise.c"
    fixture.write_text(r"""
#include <assert.h>
#include <setjmp.h>
#include <stdint.h>
#include <string.h>
#define NTAPI
typedef void VOID;
typedef void *PVOID;
typedef uint32_t ULONG;
typedef int32_t NTSTATUS;
#define STATUS_ACCESS_VIOLATION ((NTSTATUS)0xc0000005u)
#define STATUS_DATATYPE_MISALIGNMENT ((NTSTATUS)0x80000002u)
static jmp_buf trap;
static NTSTATUS delivered;
static int available, fallsThrough, deliveries, bugchecks;
static void raiseFixture(NTSTATUS status)
{
    delivered = status;
    ++deliveries;
    if (!fallsThrough) longjmp(trap, 1);
}
static PVOID WhSystemRoutine(const char *name)
{
    assert(!strcmp(name, "ExRaiseStatus"));
    return available ? (PVOID)raiseFixture : NULL;
}
static int WhStrICmp(const char *a, const char *b) { return strcmp(a, b); }
static void KeBugCheckEx(ULONG code, ULONG status, ULONG a, ULONG b, ULONG c)
{
    assert(code == 0x1e && status == (ULONG)delivered && !(a | b | c));
    ++bugchecks;
    longjmp(trap, 2);
}
""" + source[start:end] + r"""
int main(void)
{
    typedef void (*RAISE)(void);
    RAISE access, alignment;
    assert(!WhXpRaiseLookup("ExRaiseAccessViolation"));
    assert(!WhXpRaiseLookup("ExRaiseDatatypeMisalignment"));
    assert(!deliveries && !bugchecks);
    available = 1;
    assert(!WhXpRaiseLookup("RtlWalkFrameChain"));
    access = (RAISE)WhXpRaiseLookup("ExRaiseAccessViolation");
    alignment = (RAISE)WhXpRaiseLookup("ExRaiseDatatypeMisalignment");
    assert(access && alignment && access != alignment);
    if (!setjmp(trap)) { access(); assert(0); }
    assert(delivered == STATUS_ACCESS_VIOLATION && deliveries == 1 && !bugchecks);
    if (!setjmp(trap)) { alignment(); assert(0); }
    assert(delivered == STATUS_DATATYPE_MISALIGNMENT && deliveries == 2 && !bugchecks);
    fallsThrough = 1;
    if (!setjmp(trap)) { alignment(); assert(0); }
    assert(deliveries == 3 && bugchecks == 1);
    return 0;
}
""", encoding="ascii")
    probe = directory / "raise"
    subprocess.run([*CC, *FLAGS, str(fixture), "-o", str(probe)], check=True)
    subprocess.run([str(probe)], check=True, timeout=10)


def host_import_case(directory):
    source = (SRC / "host/hexport.c").read_text(encoding="ascii")
    # The unlock route, the native kernel export, the NT 3.x video pair, the
    # HAL alias and the resolver's other NT routes, in that order.
    start = source.index('        /* Route both handle kinds when the hosted data lock below')
    native_end = source.index('        /* Resolve the legacy version fallback', start)
    fallback = source.index('        if (!WhStrICmp(name, "Exfi386InterlockedDecrementLong")', native_end)
    end = source.index('        if (!WhStrICmp(name, "VerSetConditionMask"))', fallback)
    mutex_start = source.index("static BOOLEAN fastMutexFallbackAllowed(")
    mutex_end = source.index("static PVOID resolveImport(", mutex_start)
    fixture = directory / "host_import.c"
    fixture.write_text(r"""
#include <assert.h>
#include <string.h>
typedef void *PVOID;
#define WhStrICmp strcmp
#define TRUE 1
#define FALSE 0
static unsigned WhNtVersion;
static int nativeUnlock, nativeLock, nativeMap, nativeUnmap, alias, product;
static char native, fallback, nativeProduct, nativeIo, hostedPid, hostedTid;
static int haveIdentity;
static void WhUnlockResidentImageSection(void) {}
static void WhMapVideoDisplay(void) {}
/* Records 0183's and 0185's names are not looked up here. */
static PVOID WhNpxTimerLookup(const char *name) { (void)name; return NULL; }
static PVOID WhRaiseRoutine(void) { return NULL; }
static PVOID WhSystemRoutine(const char *name)
{
    if (!strcmp(name, "MmLockPagableDataSection")) return nativeLock ? &native : NULL;
    if (!strcmp(name, "MmMapIoSpace")) return nativeMap ? &nativeIo : NULL;
    assert(!strcmp(name, "MmUnmapIoSpace"));
    return nativeUnmap ? &nativeIo : NULL;
}
static PVOID real(const char *module, const char *name, int usbdTable)
{
    (void)usbdTable;
    if (!strcmp(module, "ntoskrnl.exe"))
        return nativeUnlock && !strcmp(name, "MmUnlockPagableImageSection") ? &native : NULL;
    assert(!strcmp(module, "hal.dll"));
    return alias ? &native : NULL;
}
static PVOID WhXpIdentityLookup(int process)
{ return haveIdentity ? (process ? &hostedPid : &hostedTid) : NULL; }
static PVOID WhXpNt31ProductLookup(void) { return product ? &nativeProduct : NULL; }
static PVOID WhXpDecrementLongFallback(void) { return NULL; }
/* The resolver's other NT routes, idle here. */
typedef int BOOLEAN;
#define sameImport(a, b) (!strcmp(a, b))
#define WhInterlockedSupported() TRUE
#define WhXpSListLookup(name, beforeNative, address) ((void)(name), (void)(beforeNative), (void)(address), FALSE)
#define WhXpPulseEvent() NULL
#define WhFlushQueuedDpcsRoutine() NULL
#define WhSingleTargetDpc() NULL
static PVOID WhNt31ZwWait(void) { return NULL; }
static int WhPriorityAvailable(void) { return 1; }
static int WhRuntimeAvailable(void) { return 1; }
static int WhActiveMaskAvailable(void) { return 1; }
static PVOID WhNt31ZoneRoutine(void) { return NULL; }
static PVOID WhNt4SuiteRoutine(void) { return NULL; }
""" + source[mutex_start:mutex_end] + r"""
static PVOID resolve(const char *name)
{
    PVOID p;
    int usbdTable = 0;
""" + source[start:native_end] + source[fallback:end] + r"""
    return &fallback;
}
int main(void)
{
    WhNtVersion = 0x0310;
    assert(!resolve("PsGetCurrentProcessId"));
    assert(!resolve("PsGetCurrentThreadId"));
    haveIdentity = 1;
    assert(resolve("PsGetCurrentProcessId") == &hostedPid);
    assert(resolve("PsGetCurrentThreadId") == &hostedTid);
    assert(resolve("MmUnmapVideoDisplay") == &fallback);
    alias = 1;
    assert(resolve("MmUnmapVideoDisplay") == &native);
    alias = 0;
    assert(resolve("MmIsThisAnNtAsSystem") == &fallback);
    product = 1;
    assert(resolve("MmIsThisAnNtAsSystem") == &nativeProduct);
    nativeMap = 1;
    assert(resolve("MmMapVideoDisplay") == &fallback);
    nativeUnmap = 1;
    assert(resolve("MmMapVideoDisplay") == (PVOID)WhMapVideoDisplay);
    assert(resolve("MmUnmapVideoDisplay") == &nativeIo);
    WhNtVersion = 0x0350;
    assert(resolve("MmUnlockPagableImageSection") == &fallback);
    nativeUnlock = 1;
    assert(resolve("MmUnlockPagableImageSection") == (PVOID)WhUnlockResidentImageSection);
    nativeLock = 1;
    assert(resolve("MmUnlockPagableImageSection") == &native);
    nativeLock = 0;
    WhNtVersion = 0x0351;
    assert(resolve("MmUnlockPagableImageSection") == &native);
    return 0;
}
""", encoding="ascii")
    probe = directory / "host_import"
    subprocess.run([*CC, *FLAGS, str(fixture), "-o", str(probe)], check=True)
    subprocess.run([str(probe)], check=True, timeout=10)


def vmm_raise_lookup_case(directory):
    source = (SRC / "kernel/vxd_sehx.c").read_text(encoding="ascii")
    start = source.index("PVOID WkVxdXpRaiseLookup")
    end = source.index("typedef VOID (NTAPI *BUG_CHECK)", start)
    fixture = directory / "vmm_raise.c"
    fixture.write_text(r"""
#include <assert.h>
#include <string.h>
typedef void *PVOID;
static unsigned long *WkSehBlock;
static unsigned long WkSehSelector;
static void WkExRaiseStatus(void) {}
static void WkExRaiseAccessViolation(void) {}
static void WkExRaiseDatatypeMisalignment(void) {}
static int same(const char *a, const char *b) { return !strcmp(a, b); }
""" + source[start:end] + r"""
int main(void)
{
    unsigned long block;
    const char *access = "ExRaiseAccessViolation";
    const char *alignment = "ExRaiseDatatypeMisalignment";

    assert(!WkVxdXpRaiseLookup(access, same));
    WkSehSelector = 1;
    assert(!WkVxdXpRaiseLookup(access, same));
    WkSehSelector = 0;
    WkSehBlock = &block;
    assert(!WkVxdXpRaiseLookup(alignment, same));
    WkSehSelector = 1;
    assert(WkVxdXpRaiseLookup(access, same) == (PVOID)WkExRaiseAccessViolation);
    assert(WkVxdXpRaiseLookup(alignment, same) == (PVOID)WkExRaiseDatatypeMisalignment);
    assert(WkVxdXpRaiseLookup("ExRaiseStatus", same) == (PVOID)WkExRaiseStatus);
    assert(!WkVxdXpRaiseLookup("ExRaiseException", same));
    return 0;
}
""", encoding="ascii")
    probe = directory / "vmm_raise"
    subprocess.run([*CC, *FLAGS, str(fixture), "-o", str(probe)], check=True)
    subprocess.run([str(probe)], check=True, timeout=10)


def vmm_ansi_case(directory):
    source = (SRC / "kernel/vxd_obj.c").read_text(encoding="ascii")
    start = source.index("#define WK_DDB_FLAGS")
    end = source.index("#else", start)
    fixture = directory / "vmm_ansi.c"
    fixture.write_text(r"""
#include <assert.h>
#include <stddef.h>
#include <string.h>
#define WK_CDECL
#define PASSIVE_LEVEL 0
#define WK_PLATFORM_95 1
#define WK_PLAT_INTERRUPT_FLAG 0x200
typedef unsigned char UCHAR;
typedef unsigned short USHORT;
typedef unsigned long ULONG, ULONG_PTR;
typedef const char *PCSTR;
typedef void *PVOID;
typedef unsigned long long ULONGLONG;
typedef unsigned short WCHAR, *PWSTR;
static int wideCalls;
static ULONGLONG WK_CDECL WkIfsBcsToUni(PWSTR target, PCSTR source, ULONG bytes, ULONG charSet)
{ (void)target; (void)source; (void)bytes; (void)charSet; return 0; }
static unsigned short WkFormatWideFromBcs(unsigned char c, ULONGLONG (WK_CDECL *convert)(PWSTR, PCSTR, ULONG, ULONG))
{ assert(convert == WkIfsBcsToUni); ++wideCalls; return c; }
static unsigned platform, WkIrql, flags = WK_PLAT_INTERRUPT_FLAG;
static int lookups, calls;
static ULONG ddb[14];
static ULONG WkPlatKind(void) { return platform; }
static ULONG WkCcSaveDisable(void)
{
    ULONG saved = flags;
    flags &= ~WK_PLAT_INTERRUPT_FLAG;
    return saved;
}
static void WkCcRestore(ULONG saved) { flags = saved; }
ULONG WkVmmGetDdb(PCSTR name)
{
    assert(!strcmp(name, "IFSMGR  ") && flags == WK_PLAT_INTERRUPT_FLAG);
    return ++lookups > 1 ? (ULONG_PTR)ddb : 0;
}
""" + source[start:end] + r"""
static unsigned convert(unsigned char *out, unsigned short *in,
                        unsigned length, unsigned max, unsigned charset)
{
    assert(length == 2 && max == 2 && charset == 0);
    assert(flags == WK_PLAT_INTERRUPT_FLAG && !WkIrql && *in == 0x3042);
    out[0] = 0x82;
    out[1] = 0xa0;
    ++calls;
    return 2;
}

int main(void)
{
    WK_UNI_TO_BCS table[67] = {0};
    const WK_UNI_TO_BCS *tableAddress = table;
    unsigned char bytes[2];
    USHORT initialized = 2;
    assert(!WkFormatAnsiChar(0x3042, bytes) && !lookups);
    platform = WK_PLATFORM_95;
    assert(!WkFormatAnsiChar(0x3042, bytes) && lookups == 1);
    assert(!WkFormatAnsiChar(0x3042, bytes) && lookups == 2);
    memcpy((UCHAR *)ddb + 0x0a, &initialized, sizeof(initialized));
    ddb[13] = 64;
    assert(!WkFormatAnsiChar(0x3042, bytes) && lookups == 3);
    ddb[13] = 65;
    assert(!WkFormatAnsiChar(0x3042, bytes) && lookups == 4);
    memcpy((UCHAR *)ddb + 0x30, &tableAddress, sizeof(tableAddress));
    table[64] = convert;
    assert(WkFormatAnsiChar(0x3042, bytes) == 2);
    assert(bytes[0] == 0x82 && bytes[1] == 0xa0 && calls == 1 && lookups == 5);
    WkIrql = 1;
    assert(!WkFormatAnsiChar(0x3042, bytes) && calls == 1 && lookups == 5);
    WkIrql = 0;
    flags = 0;
    assert(!WkFormatAnsiChar(0x3042, bytes) && calls == 1 && lookups == 5);
    /* The wide converter: the same platform, level and interrupt gates, then the
     * IFSMgr readiness check, before the flags-keeping thunk is called. */
    assert(WkFormatWideChar(0x41) == '?' && !wideCalls && lookups == 5);
    flags = WK_PLAT_INTERRUPT_FLAG;
    WkIrql = 1;
    assert(WkFormatWideChar(0x41) == '?' && !wideCalls && lookups == 5);
    WkIrql = 0;
    ddb[13] = 67;
    /* The BCSToUni slot (0x42) empty, then the service table absent. */
    assert(WkFormatWideChar(0x41) == '?' && !wideCalls && lookups == 6);
    memset((UCHAR *)ddb + 0x30, 0, sizeof(tableAddress));
    table[66] = convert;
    assert(WkFormatWideChar(0x41) == '?' && !wideCalls && lookups == 7);
    memcpy((UCHAR *)ddb + 0x30, &tableAddress, sizeof(tableAddress));
    assert(WkFormatWideChar(0x41) == 0x41 && wideCalls == 1 && lookups == 8);
    ddb[13] = 66;
    assert(WkFormatWideChar(0x41) == '?' && wideCalls == 1 && lookups == 9);
    return 0;
}
""", encoding="ascii")
    probe = directory / "vmm_ansi"
    subprocess.run([*CC, *FLAGS, "-m32", str(fixture), "-o", str(probe)], check=True)
    subprocess.run([str(probe)], check=True, timeout=10)


def selftest():
    include = "-I" + str(SRC / "include")
    file_flags = ["-DWK_HOST_TEST", include, "-I" + str(SRC / "qa/vmm_file_host")]
    file_helpers = ("kernel/vxd_hio.c", "kernel/vxd_sched.c", "kernel/vxd_obj.c", "host/hmathc.c")
    debug_flags = ["-DWK_HOST_TEST", include, "-I" + str(SRC / "qa/vmm_sched_host")]
    with tempfile.TemporaryDirectory() as temp:
        directory = Path(temp)
        check(directory, "open disposition control", "vxd_file.c", None, None,
              "vmm_file_test.c", file_flags, helpers=file_helpers)
        check(directory, "missing file created", "vxd_file.c",
              "return create(handle, access, attributes, iosb, NULL, 0, share, FILE_OPEN, options, NULL);",
              "return create(handle, access, attributes, iosb, NULL, 0, share, FILE_OPEN_IF, options, NULL);",
              "vmm_file_test.c", file_flags, helpers=file_helpers,
              failure="iosb.Status == STATUS_OBJECT_NAME_NOT_FOUND")
        disk_case(directory, altered=False)
        disk_case(directory, altered=True)
        host_raise_case(directory)
        host_import_case(directory)
        vmm_raise_lookup_case(directory)
        vmm_ansi_case(directory)
        check(directory, "exception status control", "wkseh_disp.c", None, None,
              "wkseh_disp_test.c", ["-DWK_HOST_TEST"])
        check(directory, "wrong exception status", "wkseh_disp.c",
              "    WkExRaiseStatus(WK_STATUS_MISALIGNMENT);",
              "    WkExRaiseStatus(WK_STATUS_ACCESS_VIOLATION);",
              "wkseh_disp_test.c", ["-DWK_HOST_TEST"],
              failure="XP datatype misalignment raises without returning")
        check(directory, "debug filter control", "vxd_obj.c", None, None, "vmm_obj_test.c", debug_flags, helpers=("host/hmathc.c",))
        check(directory, "debug filter passes an unset explicit mask", "vxd_obj.c",
              "!wkDpPrintEnabled(componentMasks, win2000Mask, component, level)",
              "!wkDpPrintEnabled(componentMasks, win2000Mask | 32, component, level)",
              "vmm_obj_test.c", debug_flags, helpers=("host/hmathc.c",), failure="filtered explicit mask")
        check(directory, "debug print filters the unconditional component", "vxd_obj.c",
              "component != WK_DP_WIN2000 && !wkDpPrintEnabled",
              "!wkDpQuery",
              "vmm_obj_test.c", debug_flags, helpers=("host/hmathc.c",),
              failure='printEx(0xffffffffu, 3, "ex")')
        check(directory, "debug filter ignores the bit index when setting", "vxd_obj.c",
              "ULONG token, bits = levelMask(level);",
              "ULONG token, bits = levelMask(level < 32 ? 3 : level);",
              "vmm_obj_test.c", debug_flags, helpers=("host/hmathc.c",), failure="query(77, 32)")


if __name__ == "__main__":
    selftest()
    print("wdxp_step11_alter: open disposition, disk volume alias, exception status, VMM ANSI conversion and debugger filter checked")
