"""Check the WDM 6.00 regressions against altered copies of the services.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
from pathlib import Path
import signal
import subprocess
import sys
import tempfile

from vmm_95ke_test import selftest as check_95_loader
from wdxp_step1_alter import CC, FLAGS, SRC, check


def check_reason_bindings(directory):
    original = (SRC / "kernel/vxd_loader.c").read_text(encoding="ascii")
    binding = "        a = WkLoaderLookup600(Wk95ReasonExports, halModule, WkPlat31WdmLevel(), name);\n"
    if original.count(binding) != 1:
        raise SystemExit("wdm600_alter: expected one Windows 95 reason binding")
    loader = directory / "vxd_loader.c"
    loader.write_text(original.replace(binding, ""), encoding="ascii")
    try:
        check_95_loader(loader)
    except subprocess.CalledProcessError as error:
        if error.returncode == -signal.SIGABRT and b"reg && dereg" in (error.stderr or b""):
            return
        raise
    raise SystemExit("wdm600_alter: missing Windows 95 reason binding passed the loader test")


def check_device_control(directory):
    original = (SRC / "kernel/vxd_loader.c").read_text(encoding="ascii")
    start = original.index("static NTSTATUS NTAPI win95DeviceIoControlFile(")
    end = original.index("\n}", start) + 2
    body = original[start:end]
    loader = directory / "vxd_loader.c"
    mutants = (
        ("wrong status", original[:start] + body.replace("return STATUS_NOT_SUPPORTED;", "return 0;") +
         original[end:], -signal.SIGABRT, b"control(&input"),
        ("wrong argument count", original[:start] +
         body.replace(", ULONG OutputBufferLength)", ")").replace("    (void)OutputBufferLength;\n", "") +
         original[end:], 1, b"Windows 95 device-control prototype"),
        ("still refused", original.replace("refused[] = {", 'refused[] = { "ZwDeviceIoControlFile",', 1),
         -signal.SIGABRT, b"Assertion `control'"),
    )
    for label, source, status, diagnostic in mutants:
        loader.write_text(source, encoding="ascii")
        try:
            check_95_loader(loader)
        except subprocess.CalledProcessError as error:
            if error.returncode != status or diagnostic not in (error.stderr or b""):
                print((error.stderr or b"").decode("ascii", errors="replace"), end="")
                raise
        else:
            raise SystemExit("wdm600_alter: Windows 95 device control passed with " + label)
    print("wdm600_alter: wrong device-control status, wrong argument count and refusal caught")


def check_nt_reason_bookkeeping(directory):
    host = (SRC / "host/hwdm600.c").read_text(encoding="ascii")
    start = host.index("/* WDK 7.1 wdm.h: KBUGCHECK_REASON_CALLBACK_RECORD")
    end = host.index("typedef NTSTATUS (NTAPI *POWER_CALLBACK)", start)
    functions = host[start:end]
    header = directory / "h600bugreason_under_test.h"
    probe = directory / "hwdm600_probe"
    for result in ("added", "removed"):
        original = f"    return {result};"
        if functions.count(original) != 1:
            raise SystemExit("wdm600_alter: expected one NT reason callback return for " + result)
        header.write_text(functions.replace(original, f"    (void){result};\n    return FALSE;"), encoding="ascii")
        subprocess.run([*CC, *FLAGS, "-I" + str(directory), str(SRC / "qa/hwdm600_test.c"),
                        "-o", str(probe)], check=True)
        run = subprocess.run([str(probe)], cwd=directory, capture_output=True, text=True, timeout=5)
        if run.returncode != 1 or "reason callback bookkeeping failed" not in run.stdout:
            raise SystemExit("wdm600_alter: NT reason callback refusal passed for " + result)


def selftest():
    include = "-I" + str(SRC / "include")
    scheduler = ["-DWK_HOST_TEST", include, "-I" + str(SRC / "qa/vmm_sched_host")]
    kit = SRC / "qa/wdm600_host"
    services = ["-DWK_HOST_TEST", "-D_NTDDK_", "-include", str(kit / "ntddk.h"),
                "-I" + str(kit), "-I" + str(SRC / "qa/vmm_hio_host"), include, "-pthread"]
    helpers = ("kernel/wdxpversion.c", "kernel/vxd_lookup.c", "kernel/vxd_approx.c",
               "kernel/wdmcpu.c", "kernel/csq.c")
    with tempfile.TemporaryDirectory() as temp:
        directory = Path(temp)
        generated = directory / "wkw120vxdlist.c"
        subprocess.run([sys.executable, "-I", "-B", str(SRC / "installer" / "wkw120list.py"),
                        str(generated)], check=True)
        check(directory, "incomplete 6.00 tier", "wkw120vxd.c",
              "    if (option == 2 && !complete600) complete120 = 0;",
              "    if (!complete600 && option == 1) complete120 = 0;",
              "wkw120vxd_test.c", [], helpers=(generated,), failure="world.CommittedLevel == 0")
        check(directory, "98-family level override published", "wkw120vxd.c",
              "WKW120_FLAG_THREAD_GROUP |\n        WKW120_FLAG_LEVEL",
              "WKW120_FLAG_THREAD_GROUP",
              "wkw120vxd_test.c", [], helpers=(generated,), failure="world.Adds == 2")
        check(directory, "unknown version form outside level gate", "wkw120vxd.c",
              "if ((entries[e].Names[k].Flags & WKW120_FLAG_OPTION) && !option) continue;",
              "if (entries[e].Names[k].Flags & WKW120_FLAG_OPTION) continue;",
              "wkw120vxd_test.c", [], helpers=(generated,), failure="world.CommittedLevel == 0 && world.RegisteredCount == 1")
        check(directory, "stack bounds first published before ESP switches", "vxd_sched.c",
              "if (*low <= sp && sp < *high) break;",
              "if (sp) break;", "vmm_sched_test.c", scheduler,
              helpers=("host/hmathc.c",), failure="(!low && !high) || (low <= local && local < high)")
        check(directory, "busy worker accepts try queue", "wdm600.c",
              "(tryOnly && !Wk600WorkerAvailable())",
              "FALSE", "wdm600_test.c", services, helpers=helpers,
              failure="!try(item, work, DelayedWorkQueue, &workRuns) && !queued")
        check(directory, "uninitialize takes a dispatch-level lock", "wdm600.c",
              "static VOID NTAPI ioUninitializeWorkItem(WK_600_WORK_ITEM *item)\n{\n    ULONG token = Wk600WorkLock();",
              "static VOID NTAPI ioUninitializeWorkItem(WK_600_WORK_ITEM *item)\n{\n"
              "    KIRQL saved = WkSvcLock();\n    ULONG token = Wk600WorkLock();\n    WkSvcUnlock(saved);",
              "wdm600_test.c", services, helpers=helpers, failure="old <= DISPATCH_LEVEL")
        check_reason_bindings(directory)
        check_device_control(directory)
        check_nt_reason_bookkeeping(directory)
        reason_header = (SRC / "kernel/wdmbugreason.h").read_text(encoding="ascii")
        for function, failure in (("wkRegisterBugCheckReason", "!reg(record"),
                                  ("wkDeregisterBugCheckReason", "!dereg(record)")):
            start = reason_header.index(function)
            altered = reason_header[:start] + reason_header[start:].replace("return FALSE;", "return TRUE;", 1)
            (directory / "altered-reason.h").write_text(altered, encoding="ascii")
            check(directory, function + " reports success", "wdm600.c",
                  '#include "wdmbugreason.h"', '#include "altered-reason.h"',
                  "wdm600_test.c", services, helpers=helpers, failure=failure)
        subprocess.run([sys.executable, str(SRC / "installer/mkw120sys.py"), "--out", str(directory)],
                       capture_output=True, check=True)
        kit = SRC / "qa/wkw120_host"
        supplement = ["-D_NTDDK_", "-DWK_W120_REMOVE", "-DWKW120_TEST_HOOKS", "-DWK_W600_98", "-DWK_HOST_TEST",
                      "-DWK_AVS_QUALIFICATION", "-DWK_AVS_QEMU_MAP98", "-include", str(kit / "ntddk.h"),
                      "-I" + str(kit), include, "-pthread"]
        shared = (directory / "wkw120tab.c", "kernel/wkw120mem.c", "kernel/wkw120opt.c", "kernel/wkw120mdl2k.c",
                  "kernel/wkw120vxd.c", "kernel/wdmcpu.c",
                  "kernel/wdxpversion.c", "kernel/wdmrtl.c", "kernel/wdmsvc.c", "kernel/wdmpower.c", "kernel/wdmext.c", "kernel/wdmrange.c",
                  "kernel/wdmsd.c", "kernel/bitmap.c", "kernel/csq.c", "kernel/remove_lock.c",
                  "kernel/wdremovedbg.c", "kernel/memory.c", "host/hmathc.c", generated)
        # These probes compile the full supplement, including the 6.00 services.
        check(directory, "missing handle-preserving delete route", "wkw120.c",
              '    if (WkW120StrEq(name, "ZwDeleteValueKey"))\n        return (PVOID)W120_ZwDeleteValueKey;\n',
              "", "wkw120_test.c", supplement, helpers=shared + ("kernel/wdm600.c",),
              failure="STATUS_SUCCESS && !valuePresent")
        check(directory, "extended queue requires an allocation", "wkw120.c",
              "    if (!routine) return FALSE;\n    if (item->Cookie == &WkW600ActiveItem)\n"
              "        return WkW600QueueWork(item, NULL, routine, type, context);",
              "    if (!routine || !WkSvcAllocate(1)) return FALSE;\n    if (item->Cookie == &WkW600ActiveItem)\n"
              "        return WkW600QueueWork(item, NULL, routine, type, context);",
              "wkw120_test.c", supplement, helpers=shared + ("kernel/wdm600.c",),
              failure="extendedRuns == Items + 1")
    print("wdm600_alter: tier, stack, work-item and delete-route mutants caught")
    print("wdm600_alter: missing Windows 95 loader binding, Windows 95 success and NT refusal mutants caught")


if __name__ == "__main__":
    selftest()
