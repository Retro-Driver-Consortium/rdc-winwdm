# The NT 3.1 to 3.51 own KMDF route in WDMHOST.SYS (record 0101, amendment
# "the own route on NT 3.1 to 3.51"): the host's decision (Host\State), the
# unconfigured marker, the own route's processor eligibility, the library's
# KeSetTargetProcessorDpc lookup and NT 3.1's loader mutex
# (kmdf_nt3_host_test.c), and the per-processor DPC flush of a
# multiprocessor NT 3.1 or 3.50 (kmdf_nt3_smp_test.c), with the host's own
# bodies and its pure header compiled against controlled kernel primitives.
# Copyright (c) 2026 Retro Driver Consortium.
# SPDX-License-Identifier: GPL-2.0-or-later
import os
from pathlib import Path
import re
import shlex
import subprocess
import tempfile


SRC = Path(__file__).resolve().parents[1]


def read(name):
    return (SRC / name).read_text(encoding="ascii")


def span(source, start, end):
    begin = source.index(start)
    return source[begin:source.index(end, begin)]


def functions(source, *names):
    found = []
    for name in names:
        match = re.search(r"^[^\n]*\b" + name + r"\([^;{}]*?\)\n\{.*?^\}", source, re.M | re.S)
        if not match:
            raise ValueError("no body for " + name)
        found.append(match[0])
    return "\n".join(found)


def extract():
    route = read("host/hkmdfroute.c")
    wdm = read("host/hwdm600.c")
    loader = read("host/hload.c")
    return "\n".join((
        span(route, "static BOOLEAN captureRan, statePublished;", "\nstatic WH_KMDF_IMAGE images[2];"),
        functions(wdm, "WhKmdfDpcCapable"),
        functions(route, "publishDecision", "publishUnconfigured", "WhKmdfRouteStart", "WhKmdfRoutePublish",
                  "WhKmdfRouteRefused"),
        span(loader, "typedef VOID (NTAPI *WH_LOADER_REGION)(VOID);",
             "/* The verified KMDF library's MmGetSystemRoutineAddress"),
        functions(loader, "kmdfLoaderRegion", "kmdfTargetDpcRoutine"),
    ))


def extract_smp():
    wdm = read("host/hwdm600.c")
    return "\n".join((
        span(wdm, "typedef NTSTATUS (NTAPI *WH_SMP_BIND)", "\n/* The PCR that fs addresses"),
        functions(wdm, "flushDpc", "smpDelay", "smpReport", "smpServe", "smpThread", "smpRefuse",
                  "WhSmpFlushStart", "WhSmpFlushState", "WhSmpProcessorNumber", "keFlushQueuedDpcs"),
    ))


def pure():
    # The copy includes the repository's headers by absolute path.
    return read("host/h600pure.h").replace('#include "../', '#include "' + SRC.as_posix() + "/")


# Each guard removed in turn; the case named must fail. A site in the pure
# header is marked PURE.
PURE = "pure:"
ALTERATIONS = (
    ("decision-unwritten", "    else publishDecision(decision, routeStatus, FALSE);",
     "    else (void)(routeStatus + decision);"),
    ("decision-status", "WhKmdfStateText(decision, (ULONG)code, text)",
     "WhKmdfStateText(decision, 0UL * (ULONG)code, text)"),
    ("decision-skip", "            return;\n        }\n        if (NT_SUCCESS(status)) ZwClose(root);",
     "            (void)0;\n        }\n        if (NT_SUCCESS(status)) ZwClose(root);"),
    ("decision-order", "    captureRan = TRUE;\n}",
     "    captureRan = TRUE;\n    publishDecision(WhKmdfHostDecision(WhKmdfBootRoute), status, FALSE);\n}"),
    ("eligibility", "Wh600KmdfOwnEligible(WhNtVersion, targetDpc != NULL,",
     "Wh600KmdfOwnEligible(WhNtVersion, targetDpc != NULL || WhNtVersion == 0x0350,"),
    ("region-decision", "        } else if (missing == WH_KMDF_NO_REGION) {", "        } else if (0) {"),
    ("eligibility", "            decision = WH_KMDF_HOST_NO_PROCESSORS;",
     "            decision = WH_KMDF_HOST_REFUSED;"),
    ("later-failure", "    if (statePublished) publishDecision(WH_KMDF_HOST_FAILED, status, TRUE);",
     "    (void)statePublished;"),
    ("later-failure", "    if (!NT_SUCCESS(laterRefusal)) publishDecision(WH_KMDF_HOST_FAILED, laterRefusal, FALSE);",
     "    if (0) publishDecision(WH_KMDF_HOST_FAILED, laterRefusal, FALSE);"),
    ("later-failure", "    if (statePublished) publishDecision(WH_KMDF_HOST_FAILED, status, TRUE);",
     "    if (statePublished) publishDecision(WH_KMDF_HOST_REFUSED, status, TRUE);"),
    ("rewrite-delete", "                removed = ZwDeleteValueKey(host, &name);",
     "                removed = STATUS_SUCCESS;"),
    ("rewrite-delete", "            if (rewrite) {\n                removed",
     "            if (rewrite && 0) {\n                removed"),
    ("rewrite-delete-log", "                if (!NT_SUCCESS(removed))\n",
     "                if (0)\n"),
    ("target-lookup", "native != NULL, WhActiveProcessorMask(NULL))) {",
     "native != NULL, WhActiveProcessorMask(NULL) & 1)) {"),
    ("target-lookup", "    case WH600_TARGET_NATIVE: return native;",
     "    case WH600_TARGET_NATIVE: return NULL;"),
    ("wait-region", "    if (recorded) loaderEnter();\n", ""),
    ("wait-failed", "    if (recorded && status != STATUS_SUCCESS) loaderLeave();\n", ""),
    ("wait-other", "    BOOLEAN recorded = loaderMutexRecorded(object);",
     "    BOOLEAN recorded = TRUE;"),
    ("release-region", "    if (loaderMutexRecorded(mutex)) loaderLeave();\n    return previous;",
     "    return previous;"),
    ("region-refusal", "        enter != NULL && !WhNt3RegionIsApproximate(), leave != NULL);",
     "        enter != NULL, leave != NULL);"),
    ("mutex-overflow", "    } else if (!loaderMutexOverflow) {", "    } else if (0) {"),
    # The unconfigured marker: written on a start without the route key,
    # whole, logged on failure, and never with the route key present.
    ("decision-skip", "            publishUnconfigured();\n            return;", "            return;"),
    ("decision-skip", "REG_SZ, (PVOID)text, sizeof(text));", "REG_SZ, (PVOID)text, sizeof(text) - sizeof(WCHAR));"),
    ("unconfigured-log", "    if (!NT_SUCCESS(status)) WhLog(\"host: KMDF unconfigured marker not written",
     "    if (0) WhLog(\"host: KMDF unconfigured marker not written"),
    ("unconfigured-route", "        HANDLE root;\n", "        HANDLE root;\n        publishUnconfigured();\n"),
    # MP NT 3.1 and 3.50: admitted only with the verified flush, refused
    # with the cause named; the library's lookup answers none there.
    ("eligibility", PURE + "    return smpVerified;\n}", "    return smpVerified || 1;\n}"),
    ("eligibility", "WhActiveProcessorMask(NULL),\n                                         smpVerified);",
     "WhActiveProcessorMask(NULL),\n                                         TRUE);"),
    ("eligibility", "Wh600KmdfDpcCause(WhActiveProcessorMask(NULL), smp), WhNtVersion,",
     "Wh600KmdfDpcCause(1, smp * 0), WhNtVersion,"),
    ("target-lookup", PURE + "    return active && !(active & (active - 1)) ? WH600_TARGET_HOST : WH600_TARGET_NONE;",
     "    return active ? WH600_TARGET_HOST : WH600_TARGET_NONE;"),
)

# The per-processor flush's guards (kmdf_nt3_smp_test.c).
SMP_ALTERATIONS = (
    ("self", "    report->SelfValid = Wh600SmpSelfValid(p, readable, atSelf);", "    report->SelfValid = 1 || readable || atSelf;"),
    ("self", PURE + "    return p != 0 && readable && atSelf == p;", "    return p != 0 && readable && (atSelf || 1);"),
    ("duplicate", PURE + "            if ((active & (1UL << j)) && reports[j].Pcr == reports[i].Pcr) {",
     "            if (0) {"),
    ("bind", PURE + "        if (reports[i].BindStatus < 0) return WH600_SMP_BIND;\n", ""),
    ("timeout", PURE + "        if (!reports[i].Reported) return WH600_SMP_TIMEOUT;\n", ""),
    ("timeout", "    if (status != STATUS_SUCCESS) {\n        for (failed = 0;",
     "    if (0) {\n        for (failed = 0;"),
    ("self", "    if (verdict != WH600_SMP_VERIFIED) {", "    if (0) {"),
    ("self", "    smpQuit = TRUE;\n", ""),
    ("create", "            smpRefuse(WH600_SMP_CREATE, cpu, status, started);\n            return;",
     "            continue;"),
    ("verified", "        if (flushMask & Wh600ProcessorBit(cpu)) {\n            if (smpVerified)",
     "        if ((flushMask & Wh600ProcessorBit(cpu)) && cpu != 3) {\n            if (smpVerified)"),
    ("verified", "    flushMask = active;\n    smpVerified = TRUE;", "    flushMask = active & 1;\n    smpVerified = TRUE;"),
    ("recheck", "        if (pcrSelf() == smpPcrs[index]) {", "        if (pcrSelf() || 1) {"),
    ("recheck", "        if (!Wh600SmpRetry(tries++)) {", "        if (!Wh600SmpRetry(14 + tries++)) {"),
    ("recheck", PURE + "    return tries >= WH600_SMP_RETRIES + WH600_SMP_REBINDS;", "    return tries >= WH600_SMP_REBINDS;"),
    ("recheck", "        if (Wh600SmpStop(tries))", "        if (0 && Wh600SmpStop(tries))"),
    # The caller let go without that processor's marker.
    ("recheck", "            status = smpBind(NtCurrentThread(), ThreadAffinityMask, &mask, sizeof(mask));\n        }\n",
     "            (void)mask;\n            KeSetEvent(&flushMarkers[index].Done, IO_NO_INCREMENT, FALSE);\n"
     "            return;\n        }\n"),
    ("priority", PURE + "#define WH600_SMP_THREAD_PRIORITY 31\n", "#define WH600_SMP_THREAD_PRIORITY 16\n"),
    ("priority", PURE + "        if (!reports[i].PriorityHeld) return WH600_SMP_PRIORITY;\n", ""),
    ("priority", "    report->PriorityHeld = smpPriority(", "    report->PriorityHeld = 1 || smpPriority("),
    ("map", "    if (!smpVerified) return FALSE;\n    index", "    index"),
    ("map", PURE + "        if ((verified & (1UL << i)) && pcrs[i] == current) return (int)i;",
     "        if ((verified || 1) && pcrs[i] == current) return (int)i;"),
)


def suite(cc, path, name, code, alterations):
    binary = path / name
    header = path / (name.replace("_test", "") + "_under_test.h")
    pure_header = path / "h600pure_under_test.h"
    base = pure()

    def compile_test(source, pure_source):
        header.write_text(source, encoding="ascii")
        pure_header.write_text(pure_source, encoding="ascii")
        subprocess.run(cc + ["-m32", "-std=c89", "-fshort-wchar", "-Wall", "-Wextra", "-Werror",
                             "-Wdeclaration-after-statement", "-O2", "-I", str(path),
                             str(SRC / "qa" / (name + ".c")), "-o", str(binary)], check=True)

    compile_test(code, base)
    subprocess.run([str(binary)], check=True)
    for case, original, altered in alterations:
        in_pure = original.startswith(PURE)
        if in_pure:
            original = original[len(PURE):]
        text = base if in_pure else code
        if text.count(original) != 1:
            raise ValueError("expected one alteration site for " + case + ": " + original)
        changed = text.replace(original, altered, 1)
        compile_test(changed if not in_pure else code, changed if in_pure else base)
        result = subprocess.run([str(binary), case], capture_output=True, text=True)
        if result.returncode != 1 or not result.stdout.startswith(case + ":"):
            raise ValueError("altered copy survived " + case + ": " + altered + ": " + result.stdout + result.stderr)
    print(f"{name}: {len(alterations)} altered copies caught")


def main():
    cc = shlex.split(os.environ.get("CC", "cc"))
    build = SRC / "build"
    build.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir=build) as folder:
        path = Path(folder)
        suite(cc, path, "kmdf_nt3_host_test", extract(), ALTERATIONS)
        suite(cc, path, "kmdf_nt3_smp_test", extract_smp(), SMP_ALTERATIONS)


if __name__ == "__main__":
    main()
