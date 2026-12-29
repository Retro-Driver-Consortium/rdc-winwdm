"""Read WKW69T/WKW69L/WKW69B debug-port output."""

# Copyright (c) 2026 Retro Driver Consortium.
# SPDX-License-Identifier: GPL-2.0-or-later

import argparse
import json
import re
import sys


BASELINE_CHECKS = ("ExQueueWorkItem", "MmMapIoSpace", "BiosRomStable")
FULL_CHECKS = (
    "IoAllocateWorkItem", "IoFreeWorkItemInCallback", "IoQueueWorkItemExAllocated",
    "IoInitializeWorkItem", "IoQueueWorkItemEx", "IoUninitializeWorkItem",
    "IoWorkItemRequeue", "IoTryQueueWorkItemBusy", "IoTryQueueWorkItemIdle",
    "IoWorkItemBurst40", "KeExpandKernelStackAndCallout",
    "KeExpandStack16384Passive", "KeExpandStack40000Passive", "KeExpandStack16384Dispatch",
    "KeExpandStack40000Dispatch", "KeExpandStackOversize", "KeExpandStackException",
    "IoWithinStackLimits", "IoConnectInterrupt", "ConnectedInterruptIrql",
    "IoConnectInterruptExFullySpecified", "ConnectedInterruptExIrql",
    "RtlIsServicePackVersionInstalled",
    "RtlDowncaseGreek", "RtlDowncaseCyrillic", "RtlDowncaseArmenian",
    "RtlDowncaseGeorgian", "RtlDowncaseDottedI", "RtlDowncaseFullwidth",
    "RtlCompareGreekInsensitive", "RtlCompareOrderInsensitive", "RtlCompareOrderSensitive",
)
# The merged probe runs these only on 9x. On NT the system's own routine is the
# one called and the probe has no stand-in behaviour to check, so it prints
# no line for them and they are not required there. The caller-storage work
# items are the exception: on 2000, XP and Server 2003 the adopted image's
# family is the stub's, the probe prints "LEVEL work_native=0" and runs them,
# and they are required there (CALLER_WORK_CHECKS); Vista's are the kernel's
# (work_native=1).
NINE_X_ONLY_CHECKS = (
    "IoInitializeWorkItem", "IoUninitializeWorkItem", "IoWorkItemRequeue",
    "KeExpandStack16384Passive", "KeExpandStack40000Passive", "KeExpandStack16384Dispatch",
    "KeExpandStack40000Dispatch", "KeExpandStackOversize", "KeExpandStackException",
    "IoConnectInterrupt", "ConnectedInterruptIrql",
    "IoConnectInterruptExFullySpecified", "ConnectedInterruptExIrql",
)
NT_CHECKS = tuple(name for name in FULL_CHECKS if name not in NINE_X_ONLY_CHECKS)
CALLER_WORK_CHECKS = ("IoInitializeWorkItem", "IoUninitializeWorkItem", "IoWorkItemRequeue")
SYSTEMS = ("9x", "98", "nt")
SERVICE_PACK_LEVELS = {"vista_sp0": 0, "win7_sp0": 1, "win7_sp1": 1, "win7_sp2": 0}
LEGACY_LOOKUPS = ("legacy_allocate_found", "legacy_queue_found", "legacy_free_found")
NATIVE_98_LEVELS = dict(wdm60=0, wdm61=0, wdm100=1, wdm110=0, wdm120=0)


def check_probe(checks, levels, errors, system="9x", work_native=None):
    probe = levels.get("probe")
    if work_native is not None and probe != 2:
        # Only the full probe reads the work-item family; an expectation
        # given for any other log is not met.
        errors.append("work_native: expected %d, but probe %r reads no work items" % (work_native, probe))
    if probe == 0:
        required = BASELINE_CHECKS
    elif probe == 1:
        required = ("LegacyWorkItem", "VersionRoutineAvailability")
        version_routines = levels.get("version_routines_found")
        if version_routines == 1:
            required += ("RtlGetVersion", "PsGetVersion", "RtlVerifyVersionInfo")
        elif version_routines != 0 or levels.get("wdm120") or levels.get("wdm60"):
            errors.append("missing version routines for the advertised level")
        elif levels.get("ps_get_found"):
            required += ("PsGetVersion",)
        found = [levels.get(name) for name in LEGACY_LOOKUPS]
        if any(value not in (0, 1) for value in found):
            errors.append("missing or invalid legacy work-item lookup readings")
        elif levels.get("legacy_work_runs") != int(all(found)):
            errors.append("legacy work-item run count differs from the lookup results")
    elif probe == 2:
        required = NT_CHECKS if system == "nt" else FULL_CHECKS
        expected_native = work_native
        work_native = levels.get("work_native")
        if system == "nt" and levels.get("kernel_image") != 1:
            errors.append("kernel_image: expected 1, read %r" % (levels.get("kernel_image"),))
        if system == "nt" and work_native not in (0, 1):
            errors.append("work_native: expected 0 or 1, read %r" % (work_native,))
        elif system != "nt" and work_native not in (None, 0):
            errors.append("work_native: expected 0, read %r" % (work_native,))
        elif expected_native is not None and work_native != expected_native:
            errors.append("work_native: expected %d, read %r" % (expected_native, work_native))
        if work_native == 0:
            required += tuple(name for name in CALLER_WORK_CHECKS if name not in required)
        service_levels = dict(SERVICE_PACK_LEVELS, wdm60=int(system != "98"))
        if system == "98":
            service_levels.update(win7=1, win8=0)
            required += ("IoIsWdmVersionAvailable", "RtlIsNtDdiVersionAvailable",
                         "RtlGetVersion", "PsGetVersion", "RtlVerifyVersionInfo")
        for name, value in service_levels.items():
            if levels.get(name) != value:
                errors.append("%s: expected %d, read %r" % (name, value, levels.get(name)))
    else:
        errors.append("missing or invalid probe identifier")
        return
    for name in required:
        if name not in checks:
            errors.append("missing check " + name)


def judge(lines, expected_level=None, system="9x", work_native=None):
    """Return checks, level readings, the failure count and completion status."""
    checks = {}
    levels = {}
    details = {}
    refused = []
    reported = None
    errors = []
    if system not in SYSTEMS:
        raise ValueError("system must be one of %r" % (SYSTEMS,))
    for raw in lines:
        line = raw.strip()
        match = re.search(
            r"(?:missing|unresolved|refused)[ -]+import\s*[:=]?\s*((?:\w+\.\w+!)?\w+)",
            line, re.I)
        if match:
            refused.append(match[1])
        if not line.startswith("WKW69T "):
            continue
        payload = line[len("WKW69T "):]
        if reported is not None:
            errors.append("probe output after DONE")
            continue
        match = re.fullmatch(r"(\w+) (ok|FAIL)", payload)
        if match:
            name, status = match.groups()
            if name in checks:
                errors.append("duplicate check " + name)
            checks[name] = status == "ok"
            continue
        match = re.fullmatch(r"LEVEL (\w+)=(\d+)", payload)
        if match:
            name, value = match.groups()
            if name in levels:
                errors.append("duplicate level " + name)
            levels[name] = int(value)
            continue
        match = re.fullmatch(r"DETAIL (\w+) (\w+)=(\d+)", payload)
        if match:
            check, key, value = match.groups()
            fields = details.setdefault(check, {})
            if key in fields:
                errors.append("duplicate detail " + check + " " + key)
            fields[key] = int(value)
            continue
        match = re.fullmatch(r"DONE failures=(\d+)", payload)
        if match:
            reported = int(match[1])
        else:
            errors.append("malformed probe line " + payload)

    actual = sum(not ok for ok in checks.values())
    if reported is None:
        errors.append("missing DONE")
    elif actual != reported:
        errors.append("DONE failure count differs from the checks")
    if reported is not None:
        if not checks or not levels:
            errors.append("missing readings")
        check_probe(checks, levels, errors, system, work_native)
    if system == "98" and expected_level is None and levels.get("probe") == 2:
        expected_level = 1
    expected = NATIVE_98_LEVELS.copy() if system == "98" else {}
    if expected_level is not None:
        enabled = int(expected_level == 1)
        opted_in = int(expected_level != 0)
        if system != "98":
            expected.update(wdm60=enabled, wdm61=0, wdm100=1, wdm110=opted_in, wdm120=opted_in)
        if opted_in:
            if system == "98" and levels.get("probe") == 1:
                for name in ("IoIsWdmVersionAvailable", "RtlIsNtDdiVersionAvailable",
                             "RtlIsServicePackVersionInstalled"):
                    if name not in checks:
                        errors.append("missing check " + name)
            major, minor, build = (6, 1, 7601) if enabled else (5, 1, 2600)
            expected.update(win7=enabled, win8=0, win7_sp1=enabled, win7_sp2=0,
                            rtl_major=major, rtl_minor=minor, rtl_build=build,
                            rtl_platform=2, rtl_sp_major=enabled, rtl_sp_minor=0,
                            ps_major=major, ps_minor=minor, ps_build=build)
        else:
            for name in ("win7", "win7_sp1"):
                if name in levels:
                    expected[name] = 0
            for name in ("rtl", "ps"):
                if name + "_major" in levels:
                    expected.update({name + "_major": 5, name + "_minor": 0,
                                     name + "_build": 2195})
    for name, value in expected.items():
        if levels.get(name) != value:
            errors.append("%s: expected %d, read %r" % (name, value, levels.get(name)))
    return {"checks": checks, "levels": levels, "details": details, "failures": actual if reported is None else reported,
            "done": reported is not None, "refused_imports": refused, "errors": errors,
            "ok": reported == actual == 0 and not refused and not errors}


def selftest():
    def level_lines(readings):
        return ["WKW69T LEVEL %s=%d" % item for item in readings.items()]

    def ok_lines(names):
        return ["WKW69T %s ok" % name for name in names]

    done = "WKW69T DONE failures=0"
    baseline_levels = dict(probe=0, wdm60=0, wdm61=0, wdm100=1, wdm110=0, wdm120=0)
    baseline = level_lines(baseline_levels) + ok_lines(BASELINE_CHECKS)
    result = judge(baseline + [done], expected_level=0)
    assert result["ok"] and result["done"] and result["levels"] == baseline_levels
    assert result["checks"] == dict.fromkeys(BASELINE_CHECKS, True)
    assert not judge(baseline[1:] + [done], expected_level=0)["ok"]
    assert not judge(baseline[:-1] + [done], expected_level=0)["ok"]
    assert not judge(baseline + ["WKW69T DONE failures=1"])["ok"]
    assert judge(baseline)["errors"] == ["missing DONE"]
    for expected in (0, 1):
        result = judge(baseline + [done], expected_level=0, system="nt", work_native=expected)
        assert not result["ok"] and result["errors"] == [
            "work_native: expected %d, but probe 0 reads no work items" % expected], result["errors"]
    result = judge(["WINWDM: missing import ntoskrnl.exe!KeAcquireGuardedMutex"])
    assert not result["ok"] and result["refused_imports"] == ["ntoskrnl.exe!KeAcquireGuardedMutex"]

    readings = dict(
        probe=1, wdm60=0, wdm61=0, wdm100=1, wdm110=1, wdm120=1,
        win7=0, win8=0, win7_sp1=0, win7_sp2=0, rtl_major=5, rtl_minor=1, rtl_build=2600,
        rtl_platform=2, rtl_sp_major=0, rtl_sp_minor=0, ps_major=5, ps_minor=1, ps_build=2600,
    )
    legacy = dict.fromkeys(LEGACY_LOOKUPS, 1)
    legacy.update(legacy_work_runs=1, version_routines_found=1)
    level_checks = ok_lines(("LegacyWorkItem", "VersionRoutineAvailability", "RtlGetVersion",
                             "PsGetVersion", "RtlVerifyVersionInfo"))
    assert judge(level_lines(dict(readings, **legacy)) + level_checks + [done], expected_level=120)["ok"]
    legacy["legacy_work_runs"] = 0
    assert not judge(level_lines(dict(readings, **legacy)) + level_checks + [done])["ok"]
    legacy.update(dict.fromkeys(LEGACY_LOOKUPS, 0))
    assert judge(level_lines(dict(readings, **legacy)) + level_checks + [done])["ok"]
    legacy["version_routines_found"] = 0
    default = dict(baseline_levels, probe=1, win7=0, win7_sp1=0, **legacy)
    assert judge(level_lines(default) + level_checks[:2] + [done], expected_level=0)["ok"]
    # PsGetVersion alone, as the 98 family publishes it without the option:
    # its own check is then required.
    alone = dict(default, ps_get_found=1)
    ps_check = ok_lines(("PsGetVersion",))
    assert judge(level_lines(alone) + level_checks[:2] + ps_check + [done], expected_level=0)["ok"]
    assert not judge(level_lines(alone) + level_checks[:2] + [done], expected_level=0)["ok"]
    assert not judge(level_lines(dict(readings, **legacy)) + level_checks[:2] + [done])["ok"]

    readings.update(probe=2, wdm60=1, win7=1, rtl_major=6, rtl_build=7601,
                    rtl_sp_major=1, ps_major=6, ps_build=7601, **SERVICE_PACK_LEVELS)
    details = ["WKW69T DETAIL IoConnectInterrupt irq=5",
               "WKW69T DETAIL ConnectedInterruptIrql locked=22"]
    full = level_lines(readings) + details + ok_lines(FULL_CHECKS)
    result = judge(full + [done], expected_level=1)
    assert result["ok"] and result["details"] == {
        "IoConnectInterrupt": {"irq": 5}, "ConnectedInterruptIrql": {"locked": 22},
    }
    assert not judge(full + [done], expected_level=0)["ok"]
    nt_lines = [item for item in full if item.split()[1] not in NINE_X_ONLY_CHECKS
                and item.split()[2:3] != ["IoConnectInterrupt"] and "ConnectedInterruptIrql" not in item]
    assert len(FULL_CHECKS) - len(NT_CHECKS) == 13
    nt_lines += ["WKW69T LEVEL kernel_image=1"]
    vista_lines = nt_lines + ["WKW69T LEVEL work_native=1"]
    result = judge([item for item in vista_lines if "kernel_image" not in item] + [done],
                   expected_level=1, system="nt")
    assert result["errors"] == ["kernel_image: expected 1, read None"], result["errors"]
    result = judge(vista_lines + [done], expected_level=1, system="nt", work_native=0)
    assert result["errors"] == ["work_native: expected 0, read 1"], result["errors"]
    assert judge(vista_lines + [done], expected_level=1, system="nt", work_native=1)["ok"]
    result = judge(vista_lines + [done], expected_level=1, system="nt")
    assert result["ok"] and not result["errors"], result["errors"]
    result = judge(nt_lines + [done], expected_level=1, system="nt")
    assert not result["ok"] and result["errors"] == ["work_native: expected 0 or 1, read None"]
    result = judge(vista_lines + [done], expected_level=1)
    assert not result["ok"] and "missing check IoUninitializeWorkItem" in result["errors"]
    assert "work_native: expected 0, read 1" in result["errors"]
    # 2000, XP and Server 2003: the stub's family, its caller-storage checks required.
    fallback_lines = nt_lines + ["WKW69T LEVEL work_native=0"]
    result = judge(fallback_lines + [done], expected_level=1, system="nt")
    assert not result["ok"] and result["errors"] == [
        "missing check " + name for name in CALLER_WORK_CHECKS], result["errors"]
    fallback_lines += ok_lines(CALLER_WORK_CHECKS)
    result = judge(fallback_lines + [done], expected_level=1, system="nt", work_native=0)
    assert result["ok"] and not result["errors"], result["errors"]
    for name in CALLER_WORK_CHECKS:
        line = "WKW69T %s ok" % name
        result = judge([item for item in fallback_lines if item != line] + [done], system="nt")
        assert not result["ok"] and result["errors"] == ["missing check " + name]
    assert judge(full + ["WKW69T LEVEL work_native=0", done], expected_level=1)["ok"]
    nt_lines = vista_lines
    for name in NT_CHECKS:
        line = "WKW69T %s ok" % name
        result = judge([item for item in nt_lines if item != line] + [done], system="nt")
        assert not result["ok"] and result["errors"] == ["missing check " + name]
    for name in FULL_CHECKS:
        line = "WKW69T %s ok" % name
        result = judge([item for item in full if item != line] + [done])
        assert not result["ok"] and result["errors"] == ["missing check " + name]
        result = judge([item if item != line else "WKW69T %s FAIL" % name for item in full]
                       + ["WKW69T DONE failures=1"])
        assert not result["ok"] and result["failures"] == 1 and not result["checks"][name]
    assert not judge(full + [details[0], done])["ok"]
    assert not judge(full + ["WKW69T DETAIL Stack size=bad", done])["ok"]
    assert not judge(full + [done, details[0]])["ok"]
    assert not judge([line.replace("vista_sp0=0", "vista_sp0=1") for line in full] + [done])["ok"]
    assert judge(baseline + [done], expected_level=0, system="98")["ok"]
    version_checks = ("IoIsWdmVersionAvailable", "RtlIsNtDdiVersionAvailable",
                      "RtlIsServicePackVersionInstalled")
    interim_120 = dict(readings, **NATIVE_98_LEVELS)
    interim_120.update(probe=1, win7=0, win7_sp1=0, rtl_major=5, rtl_build=2600,
                       rtl_sp_major=0, ps_major=5, ps_build=2600)
    interim_120.update(legacy, version_routines_found=1)
    interim_120_lines = level_lines(interim_120) + level_checks + ok_lines(version_checks)
    assert judge(interim_120_lines + [done], expected_level=120, system="98")["ok"]

    interim_600 = dict(readings, **NATIVE_98_LEVELS)
    interim_600_lines = level_lines(interim_600) + ok_lines(
        FULL_CHECKS + version_checks[:2] + ("RtlGetVersion", "PsGetVersion", "RtlVerifyVersionInfo"))
    assert judge(interim_600_lines + [done], expected_level=1, system="98")["ok"]
    assert judge(interim_600_lines + [done], system="98")["ok"]
    interim_600_level = dict(interim_600, probe=1)
    interim_600_level.update(legacy, version_routines_found=1)
    interim_600_level_lines = level_lines(interim_600_level) + level_checks + ok_lines(version_checks)
    assert judge(interim_600_level_lines + [done], expected_level=1, system="98")["ok"]
    for name in ("wdm60", "wdm110", "wdm120", "win7", "win7_sp1"):
        for lines, option in ((interim_120_lines, 120), (interim_600_lines, 1),
                              (interim_600_level_lines, 1)):
            start = "WKW69T LEVEL " + name + "="
            changed = [entry[:-1] + str(1 - int(entry[-1])) if entry.startswith(start) else entry
                       for entry in lines]
            result = judge(changed + [done], expected_level=option, system="98")
            assert not result["ok"] and any(error.startswith(name + ":") for error in result["errors"])
    print("wkw69t_judge: selftest passed")


if __name__ == "__main__":
    if sys.argv[1:] == ["selftest"]:
        selftest()
    else:
        parser = argparse.ArgumentParser(description=__doc__)
        options = parser.add_mutually_exclusive_group()
        options.add_argument("--expect-wdm60", type=int, choices=(0, 1),
                            help="verify the 6.00 option (1) or the default (0)")
        options.add_argument("--expect-level", choices=("default", "1.20", "6.00"))
        parser.add_argument("--system", choices=SYSTEMS, default="9x",
                            help="98 for the interim on Windows 98 or Me; 9x for Windows 95 or earlier 9x readings")
        parser.add_argument("--expect-work-native", type=int, choices=(0, 1),
                            help="whether the caller-storage work items are the kernel's: "
                                 "0 on 2000, XP and Server 2003, 1 on Vista")
        parser.add_argument("log")
        args = parser.parse_args()
        with open(args.log, encoding="ascii", errors="replace") as log:
            expected = {"default": 0, "1.20": 120, "6.00": 1}.get(args.expect_level, args.expect_wdm60)
            summary = judge(log, expected, args.system, args.expect_work_native)
        print(json.dumps(summary, indent=2))
        sys.exit(not summary["ok"])
