"""Check that the tests of record 0218 fail on altered copies of its code.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import os
from pathlib import Path
import shlex
import shutil
import subprocess
import sys
import tempfile

SRC = Path(__file__).resolve().parents[1]
CC = shlex.split(os.environ.get("CC", "cc"))
FLAGS = ["-m32", "-DWKW120_ELF_TEST", "-DWH_600MORE_TEST", "-std=c11", "-w", "-O2"]
MORE, PURE, HOST = "host/h600more.c", "host/h600pure.h", "host/hwdm600.c"
ROOM = "        /* A count that went round would let the owner free what is in use. */\n" \
       "        if (count > RUNDOWN_MOST - ((ULONG)value >> 1)) return FALSE;\n"
ACQUIRE = "        seen = WhInterlockedCompareExchange(cell, value + (LONG)(count << 1), value);\n"
RELEASE = "        seen = WhInterlockedCompareExchange(cell, value - (LONG)(count << 1), value);\n"

# Name, file, text, its replacement, the words of the check that must fail,
# or None where the test stops on a call of nothing.
ALTERED = (
    ("acquire after the run-down", MORE, "    while (!(value & RUNDOWN_ACTIVE)) {\n" + ROOM,
     "    for (;;) {\n" + ROOM, ""),
    ("holds past what the cell counts", MORE, ROOM, "", "0x80000000UL"),
    ("room without the holds there are", MORE, "RUNDOWN_MOST - ((ULONG)value >> 1)", "RUNDOWN_MOST", "0xfffffffeUL"),
    ("acquire counts one only", MORE, "value + (LONG)(count << 1), value", "value + 2, value", "cell == 4"),
    ("acquire without a second look", MORE, ACQUIRE + "        if (seen == value) return TRUE;\n",
     ACQUIRE + "        return TRUE;\n", "cell == 4"),
    ("release of nothing", MORE, "    if (!count) return;                 /* holds nothing, so no wait block either */\n", "", None),
    ("release counts one only", MORE, "value - (LONG)(count << 1), value", "value - 2, value", "cell == 4"),
    ("release without a second look", MORE, RELEASE + "        if (seen == value) return;\n",
     RELEASE + "        return;\n", "!cell"),
    ("every release signals", MORE, ", -(LONG)count) == (LONG)count)", ", -(LONG)count))", "!signals"),
    ("no release signals", MORE, ", -(LONG)count) == (LONG)count)", ", -(LONG)count) == 0)", "signals == 1"),
    ("wait leaves its block in the cell", MORE, "    *cell = RUNDOWN_ACTIVE;\n    other", "    other", "cell == 1"),
    ("wait counts the cell's own units", MORE, "(LONG)((ULONG)value >> 1)", "value", "signals == 1"),
    ("wait keeps its first count", MORE, "        if (seen == value) break;\n        value = seen;\n",
     "        break;\n", "told[i]"),
    ("wait with no holder", MORE, "    if (!value || value == RUNDOWN_ACTIVE) return;", "    if (value == RUNDOWN_ACTIVE) return;", "told[i]"),
    ("second wait returns early", MORE, "    if (joined) WhWait", "    if (0) WhWait", "waits == 1 && locks == 1"),
    ("second wait not on the list", MORE, "        first->Others = wait;\n", "", "first.Others"),
    ("others not told", MORE, "    for (; other; other = next) {", "    for (; 0; other = next) {", "told[1]"),
    ("one other told", MORE, "    for (; other; other = next) {", "    for (; other; other = NULL) {", "told[1]"),
    ("list not read", MORE, "    other = wait.Others;\n    unlock", "    other = NULL;\n    unlock", "told[1]"),
    ("lock left taken", MORE, "    KeSetEvent(&rundownLock, IO_NO_INCREMENT, FALSE);\n", "", "!lockTaken"),
    ("no holder leaves the object live", MORE, " : RUNDOWN_ACTIVE, value);", " : 0, value);", "cell == 1"),
    ("completed opens the object", MORE, "*(volatile LONG *)rundown = RUNDOWN_ACTIVE;", "*(volatile LONG *)rundown = 0;",
     "!Wh600RundownAcquire(&cell)"),
    ("allocated cell not set", MORE, "    if (rundown) Wh600RundownInitialize(rundown);\n    else if",
     "    if (!rundown && (type & 16)) (void)0;\n    if (rundown) ;\n    else if", "!poolCell"),
    ("no raise", MORE, "else if (type & 16)", "else if (type & 32)", "returned after a raise"),
    ("flags given to the pool", MORE, "(POOL_TYPE)(type & 7)", "(POOL_TYPE)type", "poolType == types[i]"),
    ("type 3 given to the pool", MORE, "    if ((type & 3) == 3) return NULL; ", "    ; ", "Wh600RundownAllocate(pool, 3, 0)"),
    ("rundown on every system", PURE, '"ExRundownCompleted", WH600_LEGACY_NT', '"ExRundownCompleted", WH600_UNRESTRICTED',
     "WH600_LEGACY_NT"),
    ("routine forgotten", MORE, "        if (base) bases[", "        bases[", None),
    ("name supplied without its routine", MORE, "return (BOOLEAN)(base != NULL);", "return TRUE;", "!Wh600ForwardReady("),
    ("other name taken", MORE, "return (BOOLEAN)(*a == *b);", "return (BOOLEAN)!*a;", ""),
    ("access not handed on", MORE, "(handle, access, type, mode, object, information)", "(handle, 0, type, mode, object, information)",
     "gotAccess == 0x77"),
    ("mode not handed on", MORE, "(object, access, type, mode);", "(object, access, type, 1);", "gotMode == 0"),
    ("reference by a dereference", MORE, "bases[BASE_REFERENCE])(object)", "bases[BASE_DEREFERENCE])(object)", None),
    ("dereference by a reference", MORE, "bases[BASE_DEREFERENCE])(object)", "bases[BASE_REFERENCE])(object)", ""),
    ("release that acquires", MORE, "bases[BASE_DROP_MUTEX])(mutex)", "bases[BASE_TAKE_MUTEX])(mutex)", "!strcmp(called"),
    ("safe mutex for the unsafe one", MORE, '"ExAcquireFastMutexUnsafe", BASE', '"ExAcquireFastMutex", BASE', "!strcmp(asked"),
    ("queued lock not released", MORE, "    ((DROP_QUEUED)bases[BASE_DROP_QUEUED])(handle);\n", "    (void)handle;\n", "!strcmp(called"),
    ("APCs told from DISPATCH_LEVEL on", MORE, "KeGetCurrentIrql() >= APC_LEVEL", "KeGetCurrentIrql() > APC_LEVEL",
     "Wh600AllApcsDisabled()"),
    ("lock at the level it finds", MORE, "    KeReleaseSpinLock(lock, old);\n", "    KeReleaseSpinLock(lock, DISPATCH_LEVEL);\n    (void)old;\n",
     "!irql"),
    ("tag names on every system", PURE, '"ObfReferenceObjectWithTag", WH600_FORWARD', '"ObfReferenceObjectWithTag", WH600_UNRESTRICTED',
     "WH600_FORWARD"),
    ("tolerance taken for the period", MORE, "(timer, due, (LONG)period, dpc)", "(timer, due, (LONG)tolerance, dpc)", "gotPeriod == 250"),
    ("period above MAXLONG", MORE, "period <= 0x7fffffffUL ?", "period <= 0xffffffffUL ?", "0x80000000UL"),
    ("lists without the flush", MORE, '{ "ExFlushLookasideListEx", "ExInterlockedFlushSList", BASE_FLUSH_LIST }', '{ "ExFlushLookasideListEx", "KeSetTimerEx", BASE_FLUSH_LIST }',
     "!strcmp(asked"),
    ("every active processor", MORE, "active ? connected & active : connected", "active ? active : connected", "mask == 2"),
    ("processors that do not run", MORE, "active ? connected & active : connected", "connected", "mask == 3"),
    ("no processor without the mask", MORE, "active ? connected & active : connected", "connected & active", "mask == 6"),
    ("unknown interrupt given one", MORE, "    if (!connected) return STATUS_INVALID_PARAMETER;\n", "", "Wh600InterruptAffinity(0, 3"),
    ("state no system here has", MORE, "    if (mask & ~(ULONGLONG)XSTATE_LEGACY_FLOATING_POINT) return STATUS_NOT_SUPPORTED;\n", "", "Wh600SaveExtendedState(4"),
    ("SSE registers said to be saved", MORE, "#define XSTATE_LEGACY_FLOATING_POINT 1", "#define XSTATE_LEGACY_FLOATING_POINT 3", "(2, save)"),
    ("nothing asked for, saved", MORE, "    if (!mask) {\n", "    if (0) {\n", "Wh600SaveExtendedState(0"),
    ("restore of what was not saved", MORE, "    if (*(PVOID *)save) ((FLOAT", "    ((FLOAT", None),
    ("high half of the mask", MORE, "mask & ~(ULONGLONG)XSTATE_LEGACY_FLOATING_POINT", "(ULONG)mask & ~XSTATE_LEGACY_FLOATING_POINT", "<< 62"),
    ("gaps of a range changed", MORE, "((c - range->First) & range->StrideMask) ? c :", "0 ? c :", "0x0101"),
    ("case kept in a comparison", MORE, "        if (ignoreCase && x != y) {", "        if (0) {", "upper, 5, TRUE) == 0"),
    ("lower case compared", MORE, "x = changeCase(x, WkW120Uppercase, count);", "x = changeCase(x, WkW120Lowercase, count);", "upper, 5, TRUE) == 0"),
    ("length left out", MORE, "return (LONG)(na - nb);", "return 0;", "== 2"),
    ("block settled for good, changed", MORE, "        if (old & 0x80) return STATUS_ACCESS_DENIED;\n", "", "STATUS_ACCESS_DENIED"),
    ("settled block overwritten", MORE, "&blockEnable, *(const BOOLEAN *)in, old) != old);", "&blockEnable, *(const BOOLEAN *)in, old) == -1);",
     "STATUS_ACCESS_DENIED"),
    ("option checked with no debugger", MORE, "    if (!debugger) return STATUS_DEBUGGER_INACTIVE;\n", "", "STATUS_DEBUGGER_INACTIVE"),
    ("absent debugger present", MORE, "return (BOOLEAN)(absent && *absent);", "return FALSE;", "&yes, &yes"),
    ("region past the stack", MORE, "bytes <= high - start;", "start + bytes <= high;", "0xfffff000"),
    ("second registration taken", MORE, "    if (other) {\n", "    if (0) {\n", "STATUS_ALREADY_COMMITTED"),
    ("reference kept", MORE, "    if (!entry) return;\n    ObDereferenceObject(entry->Object);\n", "    if (!entry) return;\n", "files[0].References == 1"),
    ("no reference taken", MORE, "    ObReferenceObjectByPointer(made->Object, 0, NULL, KernelMode);\n", "", "files[0].References == 2"),
    ("any object taken", MORE, "    if (type != IO_TYPE_DEVICE &&", "    if (0 && type != IO_TYPE_DEVICE &&", "STATUS_INVALID_PARAMETER_3"),
    ("short buffer taken", MORE, "bytes < sizeof(SESSION_INFORMATION)", "bytes + 1 < sizeof(SESSION_INFORMATION)", "NULL, NULL, 11"),
    ("array of the address space's size", MORE, "count > 0xffffffffUL / bytes", "count >= 0xffffffffUL / bytes", "0x1fffffff, 8"),
    ("text without its end", MORE, "return (chars + 1) * sizeof(WCHAR);", "return chars * sizeof(WCHAR);", "Wh600TextBytes(text)"),
    ("reason asked for", MORE, "    if (!device) return STATUS_INVALID_PARAMETER;\n", "    if (!device || !reason) return STATUS_INVALID_PARAMETER;\n",
     "&one, &device, NULL) == STATUS_SUCCESS"),
    ("request left in the caller's variable", MORE, "    *request = NULL;\n    if (!device)", "    if (!device)", "&& !one"),
    ("count not set", MORE, "    made->Active = 0;\n", "", "Wh600ClearPowerRequest(one, 1) == STATUS_NOT_SUPPORTED"),
    ("clear below nothing", MORE, "    if (!set && !request->Active) status = STATUS_NOT_SUPPORTED;\n    else if", "    if", "Wh600ClearPowerRequest(one, 1) == STATUS_NOT_SUPPORTED"),
    ("full count set", MORE, "set && request->Active == 0xffffffffUL", "0", "Wh600SetPowerRequest(one, 1) == STATUS_INVALID_PARAMETER"),
    ("types a driver may not use", MORE, "if (type != POWER_SYSTEM_REQUIRED) return", "if (type > 2) return", "Wh600SetPowerRequest(one, type) == STATUS_NOT_SUPPORTED"),
)

# The host file has no host build: each binding is held to its text.
BINDINGS = tuple('    E("%s", %s),\n' % pair for pair in (
    ("ExInitializeRundownProtection", "Wh600RundownInitialize"),
    ("ExReInitializeRundownProtection", "Wh600RundownInitialize"),
    ("ExAcquireRundownProtection", "Wh600RundownAcquire"),
    ("ExAcquireRundownProtectionEx", "Wh600RundownAcquireEx"),
    ("ExReleaseRundownProtection", "Wh600RundownRelease"),
    ("ExReleaseRundownProtectionEx", "Wh600RundownReleaseEx"),
    ("ExRundownCompleted", "Wh600RundownCompleted"),
    ("ExWaitForRundownProtectionRelease", "Wh600RundownWait"),
    ("ExReInitializeRundownProtectionCacheAware", "Wh600RundownInitialize"),
    ("ExAcquireRundownProtectionCacheAware", "Wh600RundownAcquire"),
    ("ExAcquireRundownProtectionCacheAwareEx", "Wh600RundownAcquireEx"),
    ("ExReleaseRundownProtectionCacheAware", "Wh600RundownRelease"),
    ("ExReleaseRundownProtectionCacheAwareEx", "Wh600RundownReleaseEx"),
    ("ExRundownCompletedCacheAware", "Wh600RundownCompleted"),
    ("ExWaitForRundownProtectionReleaseCacheAware", "Wh600RundownWait"),
    ("KeSetCoalescableTimer", "Wh600CoalescableTimer"),
    ("KeSaveExtendedProcessorState", "Wh600SaveExtendedState"),
    ("KeRestoreExtendedProcessorState", "Wh600RestoreExtendedState"),
    ("IoRegisterContainerNotification", "Wh600RegisterContainer"),
    ("IoUnregisterContainerNotification", "Wh600UnregisterContainer"),
    ("IoGetContainerInformation", "Wh600ContainerInformation"),
    ("CmKeyObjectType", "&WhKeyType"),
    ("RtlCompareUnicodeStrings", "Wh600CompareStrings"),
    ("KeSetTargetProcessorDpcEx", "keSetTargetProcessorDpcEx"),
    ("IoGetAffinityInterrupt", "ioGetAffinityInterrupt"),
    ("IoCheckShareAccessEx", "WhCov2IoCheckShareAccessEx"),
    ("IoSetShareAccessEx", "WhCov2IoSetShareAccessEx"),
    ("ExEnterCriticalRegionAndAcquireSharedWaitForExclusive", "WhCov2ExEnterCriticalRegionAndAcquireSharedWaitForExclusive"),
    ("PoCreatePowerRequest", "Wh600CreatePowerRequest"),
    ("PoSetPowerRequest", "Wh600SetPowerRequest"),
    ("PoClearPowerRequest", "Wh600ClearPowerRequest"),
    ("PoDeletePowerRequest", "Wh600DeletePowerRequest"),
    ("PoStartDeviceBusy", "WhCov2PoStartDeviceBusy"),
    ("PoEndDeviceBusy", "WhCov2PoEndDeviceBusy"),
    ("PoSetDeviceBusyEx", "WhCov2PoSetDeviceBusyEx"),
    ("ObDereferenceObjectDeferDeleteWithTag", "obDereferenceObjectDeferDeleteWithTag"),
    ("ObReferenceObjectByHandleWithTag", "Wh600ReferenceByHandleTag"),
    ("ObReferenceObjectByPointerWithTag", "Wh600ReferenceByPointerTag"),
    ("ObfReferenceObjectWithTag", "Wh600ReferenceTag"),
    ("ObfDereferenceObjectWithTag", "Wh600DereferenceTag"),
    ("KeAreAllApcsDisabled", "Wh600AllApcsDisabled"),
    ("KeAcquireGuardedMutexUnsafe", "Wh600AcquireMutexUnsafe"),
    ("KeReleaseGuardedMutexUnsafe", "Wh600ReleaseMutexUnsafe"),
    ("KeAcquireSpinLockForDpc", "Wh600AcquireLockForDpc"),
    ("KeReleaseSpinLockForDpc", "Wh600ReleaseLockForDpc"),
    ("KeAcquireInStackQueuedSpinLockForDpc", "Wh600AcquireQueuedLockForDpc"),
    ("KeReleaseInStackQueuedSpinLockForDpc", "Wh600ReleaseQueuedLockForDpc"),
)) + (
    "    (void)tag;\n    obDereferenceObjectDeferDelete(object);\n",
    "    (void)filter; (void)flags; (void)related;\n    return etwWrite(handle, event, activity, count, data);\n",
    "    data.Size = etwLog ? Wh600TextBytes(string) : 0;    /* only the log uses it */\n",
    "    return etwWrite(handle, &event, activity, 1, string ? &data : NULL);\n",
    "Wh600PcwTooMany(((const WK_PCW_INFO *)info)->CounterCount, sizeof(WK_PCW_COUNTER))",
    "if (Wh600PcwTooMany(count, sizeof(WK_PCW_DATA))) return STATUS_INTEGER_OVERFLOW;",
    "        more = (BOOLEAN)(link && count > (*link)->Blocks);\n        WK_PCW_UNLOCK(token);\n        if (more) return STATUS_INVALID_PARAMETER_4;\n",
    'E("EtwWriteEx", etwWriteEx), E("EtwWriteString", etwWriteString),\n',
    'E("PcwCreateInstance", pcwCreateInstance),\n    E("PcwAddInstance", Wh600PcwAddInstance), E("PcwRegister", pcwRegister),',
    "    Wh600MoreInit();\n",
    "    if (requirement == WH600_KEY_TYPE) return (BOOLEAN)(WhKeyType != NULL);\n",
    "#define WK_CRT_ANSI_CHAR WkFormatAnsiChar\n",
    "    WH_SLIST_FLUSH flush = (WH_SLIST_FLUSH)Wh600FlushList();\n",
    "    status = Wh600InterruptAffinity(WhInterruptMask(interrupt), knownActive, &mask);\n",
    "    switch (Wh600TargetEx(targetDpc != NULL, (int)processorCount)) {\n",
    "    processorCount = WhProcessorCount(NULL);\n",
    "    if (requirement == WH600_RESOURCE_WAIT) return WhCov2cWaitReady();\n",
    "    if (requirement == WH600_FORWARD) return Wh600ForwardReady(name, kernel);\n",
    "        return (BOOLEAN)(WhNtVersion < 0x0400 && WhNpxAvailable() && Wh600ForwardReady(name, kernel));\n",
    "    return Wh600RundownAllocate(allocateRundownPool, type, tag);\n",
)

COPIED = ("host/h600more.h", "kernel/wkw120downcase.h", MORE, PURE, "qa/h600more_host.h", "qa/h600more_test.c",
          "qa/wdxpbusquery_model.h", "qa/wdm600_host/resource.h", "kernel/wdxpversion.h", "include/wkwdfroute.h")


def bindings(text):
    return [b for b in BINDINGS if text.count(b) != 1]


def build(tree):
    image = tree / "probe"
    made = subprocess.run([*CC, *FLAGS, str(tree / "qa/h600more_test.c"), str(tree / MORE), "-o", str(image)],
                          capture_output=True, text=True, timeout=300)
    if made.returncode:
        raise SystemExit("h600more_alter: a copy did not build\n" + made.stderr)
    return subprocess.run([str(image)], capture_output=True, text=True, timeout=60)


def selftest():
    texts = {name: (SRC / name).read_text(encoding="ascii") for name in (MORE, PURE, HOST)}
    wrong = bindings(texts[HOST])
    if wrong:
        raise SystemExit("h600more_alter: hwdm600.c does not hold once: " + wrong[0])
    for binding in BINDINGS:
        if not bindings(texts[HOST].replace(binding, "")):
            raise SystemExit("h600more_alter: a missing binding passes: " + binding)
    with tempfile.TemporaryDirectory() as temp:
        tree = Path(temp)
        for name in COPIED:
            (tree / name).parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(SRC / name, tree / name)
        shutil.copytree(SRC / "qa/wkw120_host", tree / "qa/wkw120_host")
        run = build(tree)
        if run.returncode:
            raise SystemExit("h600more_alter: the unaltered copy fails: " + run.stdout)
        for case, name, old, new, words in ALTERED:
            if texts[name].count(old) != 1:
                raise SystemExit("h600more_alter: not one place for " + case)
            (tree / name).write_text(texts[name].replace(old, new), encoding="ascii")
            run = build(tree)
            (tree / name).write_text(texts[name], encoding="ascii")
            if words is None:
                refused = run.returncode < 0
            else:
                refused = run.returncode == 1 and run.stdout.startswith("FAIL ") and words in run.stdout
            if not refused:
                raise SystemExit("h600more_alter: %s: exit %d %s" % (case, run.returncode, run.stdout))
    print("h600more_alter: %d altered copies failed their checks, %d bindings held" % (len(ALTERED), len(BINDINGS)))


if __name__ == "__main__":
    sys.exit(selftest())
