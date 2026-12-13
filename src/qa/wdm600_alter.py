"""Check the WDM 6.00 regressions against altered copies of the services.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
from pathlib import Path
import subprocess
import sys
import tempfile

from wdxp_step1_alter import SRC, check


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
    print("wdm600_alter: incomplete tiers, 98-family level override, wrong stack limits, work-item regressions and missing delete route caught")


if __name__ == "__main__":
    selftest()
