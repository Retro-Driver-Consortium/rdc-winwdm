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
    subprocess.run([*CC, *FLAGS, "-pthread", "-DWKW120_TEST", "-I" + str(SRC / "w120"),
                    "-I" + str(SRC / "qa"), str(directory / "disk.c"), "-o", str(probe)], check=True)
    result = subprocess.run([str(probe)], capture_output=True, text=True, cwd=directory, timeout=35)
    if altered:
        assert result.returncode == 1 and 'IoVolumeDeviceToDosName", 0) == (PVOID)0x9106' in result.stdout
    else:
        result.check_returncode()


def host_raise_case(directory):
    source = (SRC / "host/hkernel2.c").read_text(encoding="ascii")
    start = source.index("typedef VOID (NTAPI *WH_RAISE_STATUS)")
    end = source.index("static VOID NTAPI dbgBreakPointWithStatus", start)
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
        check(directory, "exception status control", "wkseh_disp.c", None, None,
              "wkseh_disp_test.c", ["-DWK_HOST_TEST"])
        check(directory, "wrong exception status", "wkseh_disp.c",
              "    WkExRaiseStatus(WK_STATUS_MISALIGNMENT);",
              "    WkExRaiseStatus(WK_STATUS_ACCESS_VIOLATION);",
              "wkseh_disp_test.c", ["-DWK_HOST_TEST"],
              failure="XP datatype misalignment raises without returning")
        check(directory, "debug filter control", "vxd_obj.c", None, None, "vmm_obj_test.c", debug_flags)
        check(directory, "debug filter enables information", "vxd_obj.c",
              "    if (mask & 1) emit(format, arguments);",
              "    if (mask & 3) emit(format, arguments);",
              "vmm_obj_test.c", debug_flags, failure='xpDebug(1, "filtered %u", 3U)')


if __name__ == "__main__":
    selftest()
    print("wdxp_step11_alter: open disposition, disk volume alias, exception status and debugger filter caught")
