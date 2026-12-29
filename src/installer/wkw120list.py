"""The name list of WKW120.VXD (design records 0039, section 3.5, and 0041,
section 7), generated from docs/testing/wdm-120-surface/native.csv.

    python3 installer/wkw120list.py OUT.c
    python3 installer/wkw120list.py selftest

The list holds every pair of native.csv whose state on at least one of 98
first edition, 98 Second Edition and Millennium Edition is exact or partial
(74 under ntoskrnl.exe and 1, KeFlushWriteBuffer, under hal.dll), then every
pair recorded none on a 98-family system with an approximation (0042,
section 4.3), flagged option. The names are grouped by module, ntoskrnl.exe
first, each group in ascending name order, and numbered from 1 across the
whole list: a name's number is its detector image, WKDnnnnn.SYS (0041,
section 6), which installer/mkdetect.py writes from this same list, so that
the two cannot disagree. The option names follow the default 75, so those
keep their numbers. At the end of the list is the one level name,
IoIsWdmVersionAvailable followed by the diagnostic replacements, each
in its own entry with no detector (0042, sections 4.2 and 4.6, and 0108).
The VxD uses the flagged level entry for the internal compatibility tier
and withholds it from the 98-family loader.

Each name carries beside it the facts of records 0041, section 7, and 0042,
section 4.3: a held flag that permits detection and suppresses registration,
the option flag, and a flag for the four remove-lock forms (0083, 4.3).
Without the option, the wait form still requires the acquire form absent.

Further entries (record 0039, section 3.5) come from files
installer/wkw120list-*.txt, one name per line,
'module library initializer name' separated by spaces, the initializer '-'
for none, '#' starting a comment; their names follow this record's in the
list, numbered on, so that each has its detector. A name of such a file
carries no flag. The 6.00 inventory in wkw120list-600.txt uses the same
library as 1.20 and has its own entry after the existing detectors. A name
shared with 1.20 keeps its existing table slot and detector. A name of
LATE_600 has its detector after the KMDF detectors, which keep theirs. A name of
TAIL_600 has its detector after the record 0090 forms, so that none moves. The level
name follows all the entries.

OUT.c is a C source of the const tables, included in WKW120.VXD's link. It is
a build artifact, never tracked. The cross-check that the library
WKW120.SYS exports every listed name (0041, section 7) belongs to the
supplement's step and is not made here.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import csv
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
EXTRA_GLOB = "wkw120list-"
NATIVE = os.path.join(HERE, "..", "..", "docs", "testing", "wdm-120-surface", "native.csv")

MODULES = ("ntoskrnl.exe", "hal.dll")
SUPPLIED = ("exact", "partial")
SNPRINTF = "_snprintf"
FORMAT_REPLACEMENTS = ("_snprintf", "DbgPrint", "_snwprintf", "_vsnprintf", "_vsnwprintf",
                       "sprintf", "swprintf", "vsprintf")
XP_DEBUG = frozenset(("DbgPrintEx", "vDbgPrintEx", "vDbgPrintExWithPrefix",
                      "DbgQueryDebugFilterState", "DbgSetDebugFilterState"))

# The Flags bits of a listed name (wkw120vxd.h).
W120_HELD = 1
W120_OPTION = 2
W120_LEVEL = 4
W120_XP_EXTRA = 8
W120_CX8 = 16
W120_RANGE = 32
W120_PLATFORM = 64
W120_REPLACE_NATIVE = 128
W120_NATIVE_WRAPPER = 256
W120_SCOPED = 512
# Keep the existing detector sequence for these FE forms.
FE_PLATFORM = {
    "KeEnterCriticalRegion", "KeLeaveCriticalRegion",
    "PoRegisterSystemState", "PoUnregisterSystemState",
}
PLATFORM = FE_PLATFORM | {"MmAllocatePagesForMdl", "MmFreePagesFromMdl"}
W120_600 = 1024
W120_REMOVE_LOCK = 2048
W120_WORK_QUEUE = 4096
W120_WORK_ALLOC = 16384
W120_DEVICE_EJECT = 32768
# With W120_HELD: a refusal whose reason record 0109 records, outside the
# completeness gate (record 0042, section 4.6; maintainers: "Level, skip refused").
W120_REFUSED = 65536
DEVICE_EJECT = "IoRequestDeviceEjectEx"
# The names the first edition took after the step records of record 0063 were
# written (record 0109, section 12). A record of a step still reads them held
# there; the publication and the INF converter's names table do not.
FIRST_EDITION_LATER = frozenset((
    "IoAllocateController", "IoCreateController", "IoDeleteController", "IoFreeController",
    "HalMakeBeep", "MmIsAddressValid", "MmMapVideoDisplay", "MmUnmapVideoDisplay",
    "PsGetVersion", "RtlGetCallersAddress", "MmSystemRangeStart", "MmUserProbeAddress",
    "KdDebuggerEnabled"))
# 6.00 names added after every detector was numbered (record 0086, amendment
# 6): their detectors follow the KMDF detectors, so that none moves.
LATE_600 = ("sscanf_s",)
# 6.00 names added after the record 0090 forms were numbered: their
# detectors follow those forms, in this order, so that none moves.
# Record 0086, amendment 8: the secure run-time routines and the performance
# counter library of Windows 7's kernel.
AMENDMENT8_600 = ("PcwCloseInstance", "PcwCreateInstance", "PcwRegister", "PcwUnregister",
                  "memcpy_s", "sprintf_s", "strcat_s", "strcpy_s", "strncpy_s", "strnlen")
# Record 0083 section 10 (phase 1): the surveyed driver imports.
SECTION10_600 = ("ExAllocateCacheAwareRundownProtection", "ExFreeCacheAwareRundownProtection",
                 "MmAllocatePagesForMdlEx", "MmBadPointer", "RtlRandomEx")
# Record 0083 section 11 (phase 2): the portable fallbacks, then the names
# supplied on Windows 95 and the 98 family only.
SECTION11_600 = ("FirstEntrySList", "RtlNumberOfSetBitsUlongPtr", "RtlCmDecodeMemIoResource",
                 "RtlCmEncodeMemIoResource", "RtlFindClosestEncodableLength", "RtlIoDecodeMemIoResource",
                 "RtlIoEncodeMemIoResource", "RtlGetEnabledExtendedFeatures", "PoQueryWatchdogTime",
                 "KeQueryDpcWatchdogInformation", "KdChangeOption", "PsWrapApcWow64Thread",
                 "IoCheckShareAccessEx", "IoSetShareAccessEx", "ExInitializeRundownProtectionCacheAware",
                 "ExSizeOfRundownProtectionCacheAware", "IoReportInterruptActive",
                 "IoReportInterruptInactive", "RtlQueryRegistryValuesEx",
                 "KeRegisterProcessorChangeCallback", "KeDeregisterProcessorChangeCallback",
                 "KeIpiGenericCall", "IoRegisterContainerNotification",
                 "IoUnregisterContainerNotification", "IoGetContainerInformation",
                 "MmIsDriverVerifyingByAddress", "ExReleaseResourceAndLeaveCriticalRegion")
TAIL_600 = AMENDMENT8_600 + SECTION10_600 + SECTION11_600
# The section 11 names Wk600Exports gives only in the 95 and 98-family builds.
NINEX_ONLY_600 = ("KeIpiGenericCall", "IoRegisterContainerNotification",
                  "IoUnregisterContainerNotification", "IoGetContainerInformation",
                  "MmIsDriverVerifyingByAddress", "ExReleaseResourceAndLeaveCriticalRegion")
# Names of a group win7-delta.csv excludes that a driver's need brings into
# the tier (record 0086, amendment 8: the Intel 8260's Pcw imports).
NEED_600 = frozenset(("PcwCloseInstance", "PcwCreateInstance", "PcwRegister", "PcwUnregister"))
# The 98-family forms of record 0090 (sections 3.2, 3.19 and 3.21): XP
# additions registered where their own detector reports the import
# undefined. Their detectors follow all earlier entries, so that none
# moves. (module, name, systems natively on, the boot names the form calls.)
XP98_LATE_FORMS = (
    ("hal.dll", "ExTryToAcquireFastMutex", (), "hal:KfRaiseIrql hal:KfLowerIrql"),
    ("ntoskrnl.exe", "RtlLargeIntegerDivide", (), "ExRaiseStatus"),
    ("ntoskrnl.exe", "ExUuidCreate", (), "hal:KeGetCurrentIrql KeQuerySystemTime KeQueryInterruptTime "
     "KeGetCurrentThread KeInitializeMutex KeWaitForSingleObject KeReleaseMutex "
     "ZwCreateKey ZwOpenKey ZwSetValueKey ZwQueryValueKey ZwClose"),
)

W120_WORK_EXTENDED = 8192
WORK_EXTENDED = {"IoSizeofWorkItem", "IoInitializeWorkItem", "IoUninitializeWorkItem",
                 "IoQueueWorkItemEx", "IoTryQueueWorkItem"}
TIER_SOURCE = os.path.join(HERE, "..", "kernel", "wdm600.c")
KMDF_SOURCE = os.path.join(HERE, "..", "kernel", "wdmkmdf.c")
DELTA = os.path.join(HERE, "..", "..", "docs", "testing", "wdm-600-surface", "win7-delta.csv")
SYSTEMS_98 = ("98 FE", "98 SE", "ME")
VERSION_600 = {"PsGetVersion", "RtlGetVersion", "RtlVerifyVersionInfo"}
W120_REPLACE = 131072
W120_CONTROLLER = 262144
W120_SE_LATER = 524288
W120_FE_OPTION = 1048576
W120_THREAD_GROUP = 2097152
# One private override family, outside the legacy detector numbering.
THREAD_GROUP = (
    "KeWaitForMultipleObjects", "KeWaitForSingleObject",
    "ObReferenceObjectByHandle", "ObReferenceObjectByPointer",
    "ObfDereferenceObject", "ObfReferenceObject",
    "PsCreateSystemThread", "PsTerminateSystemThread",
    "ZwClose", "ZwWaitForSingleObject",
)
# The approximation's file (0042, section 4.6): a row recorded none on a
# 98-family system with it joins the list as an option name.
APPROX_FILE = "kernel/wkw120opt.c"

# The guest reading gates of question 502 (0041, section 4.2).
# A name is detected while its flag is set and registered once it clears.
WAIT_READING = set()
REMOVE_LOCK_WAIT = "IoReleaseRemoveLockAndWaitEx"
REMOVE_LOCK = {"IoAcquireRemoveLockEx", "IoInitializeRemoveLockEx",
               "IoReleaseRemoveLockEx", REMOVE_LOCK_WAIT}
# The default wait form remains gated by the acquire detector (0041, section 7).
# On the 98 family the option reserves VMM address space up front and
# maps verified write-back frames there without allocating at map time.
RESERVED_MAPPING_98 = frozenset((
    "MmAllocateMappingAddress", "MmFreeMappingAddress",
    "MmMapLockedPagesWithReservedMapping", "MmUnmapReservedMapping",
))
# The native provider DDIs belong to WMIDRV. NTKERN exposes neither its
# provider registry nor a way to create native WMI block objects.
WMI_CONSUMERS_98 = frozenset((
    "IoWMIDeviceObjectToInstanceName", "IoWMIExecuteMethod",
    "IoWMIHandleToInstanceName", "IoWMIOpenBlock", "IoWMIQueryAllData",
    "IoWMIQueryAllDataMultiple", "IoWMIQuerySingleInstance",
    "IoWMIQuerySingleInstanceMultiple", "IoWMISetNotificationCallback",
    "IoWMISetSingleInstance", "IoWMISetSingleItem",
))
# KeReadStateMutex cannot read XP dispatcher state from a native VWIN32 mutex.
MUTEX_STATE_98 = frozenset(("KeReadStateMutex",))
# Keep the detectors and their IDs for capabilities the supplement cannot
# supply. The loader may still find a native provider for these names.
REFUSED_98 = frozenset((
    "ExAcquireSharedWaitForExclusive",
    "IoRequestDeviceEject",
)) | WMI_CONSUMERS_98 | MUTEX_STATE_98
# The target-change worker takes the image hold installed with either option.
OPT_IN_FORMS_98 = frozenset(("IoReportTargetDeviceChangeAsynchronous",))
# A 6.00 composite over a refused base name is refused on the 98 family for
# its base name's reason (record 0109, section 9); Windows 95 keeps its form.
REFUSED_600_98 = frozenset(("ExEnterCriticalRegionAndAcquireSharedWaitForExclusive",))
REGION_COMPOSITES_98 = frozenset((
    "ExEnterCriticalRegionAndAcquireResourceExclusive",
    "ExEnterCriticalRegionAndAcquireResourceShared",
    "ExReleaseResourceAndLeaveCriticalRegion",
))
# The one split name (0041, section 7): supplied on 98 first edition alone,
# told apart by the absence of its partner, never by a version number.
REQUIRES_ABSENT = {
    "IoReleaseRemoveLockAndWaitEx": "IoAcquireRemoveLockEx",
    "KeEnterCriticalRegion": "KeLeaveCriticalRegion",
    "KeLeaveCriticalRegion": "KeEnterCriticalRegion",
    "PoRegisterSystemState": "PoUnregisterSystemState",
    "PoUnregisterSystemState": "PoRegisterSystemState",
    "MmAllocatePagesForMdl": "MmFreePagesFromMdl",
    "MmFreePagesFromMdl": "MmAllocatePagesForMdl",
}


def module_of(cell):
    """native.csv's Module, as the registered module name."""
    return {"NTOSKRNL.EXE": "ntoskrnl.exe", "HAL.DLL": "hal.dll"}[cell]


def extra(folder=HERE):
    """The further entries' names: [(module, library, initializer, name)]."""
    out = []
    for f in sorted(os.listdir(folder)):
        if f == "wkw120list-600.txt" or not (f.startswith(EXTRA_GLOB) and f.endswith(".txt")):
            continue
        with open(os.path.join(folder, f), encoding="ascii") as fh:
            for line in fh:
                line = line.split("#", 1)[0].strip()
                if not line:
                    continue
                parts = line.split()
                if len(parts) != 4:
                    raise SystemExit("%s: %r is not 'module library initializer name'" % (f, line))
                out.append((parts[0], parts[1], None if parts[2] == "-" else parts[2], parts[3]))
    return out


XP_CASE_OPTION = frozenset((
    "RtlCompareString", "RtlEqualString", "RtlPrefixUnicodeString",
    "RtlUpcaseUnicodeChar", "RtlUpcaseUnicodeString", "RtlUpperChar", "RtlUpperString",
))

XP_OPTION = XP_CASE_OPTION | {"RtlCheckRegistryKey", "RtlCreateRegistryKey"}

XP_MEMORY = ("MmIsAddressValid", "MmMapVideoDisplay", "MmUnmapVideoDisplay")
XP_UNCACHED = ("MmAllocateNonCachedMemory", "MmFreeNonCachedMemory")
XP_CONTIGUOUS = ("MmAllocateContiguousMemorySpecifyCache", "MmFreeContiguousMemorySpecifyCache")
XP_MEMORY_PAIRS = {**dict(zip(XP_UNCACHED, reversed(XP_UNCACHED))),
                   **dict(zip(XP_CONTIGUOUS, reversed(XP_CONTIGUOUS)))}
XP_OWNED_MEMORY = XP_UNCACHED + ("MmIsNonPagedSystemAddressValid",) + XP_CONTIGUOUS
XP_9X_VERSION = ("PsGetVersion", "MmSystemRangeStart", "MmUserProbeAddress", "KdDebuggerEnabled")
XP_NLS_OEM = ("NlsMbOemCodePageTag",)
XP_9X_DATA = XP_9X_VERSION[1:] + XP_NLS_OEM
XP_9X_RTL_VERSION = ("RtlGetVersion", "RtlVerifyVersionInfo")
XP_9X_FRAMES = ("RtlGetCallersAddress",)
XP_9X_BUS = (("hal.dll", "HalGetBusDataByOffset"), ("ntoskrnl.exe", "IoQueryDeviceDescription"))
SECURITY_PAIR = {"ObGetObjectSecurity", "ObReleaseObjectSecurity"}

XP_CONTROLLERS = ("IoAllocateController", "IoCreateController",
                  "IoDeleteController", "IoFreeController")

# Ordered to keep existing detector numbers as XP steps add rows.
LEGACY_XP_EXTRA = (
    ("hal.dll", "HalSetBusData"),
    ("hal.dll", "KeAcquireSpinLock"),
    ("hal.dll", "KeRaiseIrqlToDpcLevel"),
    ("hal.dll", "KeReleaseSpinLock"),
    ("ntoskrnl.exe", "ExfInterlockedCompareExchange64"),
    ("ntoskrnl.exe", "Exfi386InterlockedDecrementLong"),
    ("ntoskrnl.exe", "InterlockedExchangeAdd"),
    ("ntoskrnl.exe", "KeReadStateMutex"),
    ("ntoskrnl.exe", "MmIsThisAnNtAsSystem"),
    ("ntoskrnl.exe", "VerSetConditionMask"),
    ("ntoskrnl.exe", "RtlCharToInteger"),
    ("ntoskrnl.exe", "RtlCopyString"),
    ("ntoskrnl.exe", "RtlFindNextForwardRunClear"),
    ("ntoskrnl.exe", "RtlLargeIntegerNegate"),
    *(("ntoskrnl.exe", name) for name in sorted(XP_CASE_OPTION)),
    ("ntoskrnl.exe", "ExExtendZone"),
    ("ntoskrnl.exe", "ExInitializeZone"),
    ("ntoskrnl.exe", "RtlCheckRegistryKey"),
    ("ntoskrnl.exe", "RtlCreateRegistryKey"),
    ("ntoskrnl.exe", "SeValidSecurityDescriptor"),
    ("ntoskrnl.exe", "ZwOpenFile"),
    ("ntoskrnl.exe", "KeBugCheck"),

)

XP_EXTRA = LEGACY_XP_EXTRA + (
    *(("ntoskrnl.exe", name) for name in XP_CONTROLLERS),
    ("hal.dll", "HalMakeBeep"),
    *(("ntoskrnl.exe", name) for name in XP_MEMORY + XP_9X_VERSION + XP_9X_FRAMES + XP_9X_RTL_VERSION + XP_NLS_OEM),
    *XP_9X_BUS,
    *(("ntoskrnl.exe", name) for name in XP_OWNED_MEMORY),
)


# The range-list family is registered as a unit on 98 and kept native on 2000.
XP98_RANGES = (
    "RtlAddRange", "RtlCopyRangeList", "RtlDeleteOwnersRanges", "RtlDeleteRange",
    "RtlFindRange", "RtlFreeRangeList", "RtlGetFirstRange", "RtlGetNextRange",
    "RtlInitializeRangeList", "RtlInvertRangeList", "RtlIsRangeAvailable",
)

# 98-family forms outside native.csv's WDM level inventory. Keep these
# after the existing detectors. Native-on cells describe the media for
# the build manifest; the VxD always tests the actual import at run time.
XP98_FORMS = (
    ("ntoskrnl.exe", "ExInterlockedExtendZone", ("ME",), "hal:KfAcquireSpinLock hal:KfReleaseSpinLock"),
    ("ntoskrnl.exe", "IoCallDriver", (), "IofCallDriver"),
    ("hal.dll", "KeAcquireSpinLockRaiseToSynch", (), "hal:KfRaiseIrql"),
    ("hal.dll", "KeAcquireInStackQueuedSpinLock", (), "hal:KfRaiseIrql"),
    ("hal.dll", "KeReleaseInStackQueuedSpinLock", (), "hal:KfLowerIrql"),
    ("ntoskrnl.exe", "KeAcquireInStackQueuedSpinLockAtDpcLevel", (), "-"),
    ("ntoskrnl.exe", "KeReleaseInStackQueuedSpinLockFromDpcLevel", (), "-"),
    ("ntoskrnl.exe", "ExInterlockedAddUlong", (), "ExfInterlockedAddUlong"),
    ("ntoskrnl.exe", "ExInterlockedInsertHeadList", (), "ExfInterlockedInsertHeadList"),
    ("ntoskrnl.exe", "ExInterlockedInsertTailList", (), "ExfInterlockedInsertTailList"),
    ("ntoskrnl.exe", "ExInterlockedRemoveHeadList", (), "ExfInterlockedRemoveHeadList"),
    ("ntoskrnl.exe", "IoGetAttachedDevice", (), "-"),
    ("hal.dll", "KeLowerIrql", (), "hal:KfLowerIrql"),
    ("ntoskrnl.exe", "KeQueryTickCount", (), "KeTickCount"),
    ("hal.dll", "KeRaiseIrqlToSynchLevel", (), "hal:KfRaiseIrql"),
    ("ntoskrnl.exe", "KeWaitForMutexObject", (), "KeWaitForSingleObject"),
    *(("ntoskrnl.exe", name, (), "-") for name in XP98_RANGES),
    ("ntoskrnl.exe", "IoAttachDeviceToDeviceStackSafe", (), "-"),
    ("ntoskrnl.exe", "IoMakeAssociatedIrp", (), "IoAllocateIrp"),
)

# These forms are selected by a private binder or direct imports of
# WKW120.SYS. Their detectors keep their existing numbers.
XP98_SCOPED = {"KeAcquireSpinLockRaiseToSynch", "KeDelayExecutionThread"}
# Scoped on 98 SE and Me, where the system's own export serves every image
# (record 0109, section 3.2); on 98 FE, which has no such export, the
# supplement publishes the form to every driver, so it carries no scoped flag
# and the loader's detection (absent on FE alone) decides.
XP98_FE_PUBLISHED = {"KeAcquireSpinLockRaiseToSynch"}
XP98_WRAPPERS = (
    ("ntoskrnl.exe", "KeDelayExecutionThread", (), "KeDelayExecutionThread"),
)

# Report these absent native XP imports without answering them. STREAM.SYS
# stays out of the boot probes because it is a separate native PE provider.
XP98_HELD = (
    ("ntoskrnl.exe", "ZwYieldExecution"),
    ("ntoskrnl.exe", "KeDeregisterBugCheckReasonCallback"),
    ("ntoskrnl.exe", "KeRegisterBugCheckReasonCallback"),
)
# The detector generator uses this legacy list name for the tail's
# module/name pairs. Keep its numbering when the row gains a provider.
XP98_HELD_TAIL = (("ntoskrnl.exe", "SeSinglePrivilegeCheck"),)
XP98_FORM_TAIL = tuple((module, name, (), "-") for module, name in XP98_HELD_TAIL)


def xp98_wrappers(seen=()):
    """Reject wrappers that would publish a refused or duplicate name."""
    seen = set(seen)
    for module, name, _, _ in XP98_WRAPPERS:
        key = module, name, "WKW120.SYS"
        if name in REFUSED_98:
            raise SystemExit("wkw120list: refused wrapper %s" % name)
        if key in seen:
            raise SystemExit("wkw120list: %s %s twice" % (module, name))
        seen.add(key)
    return XP98_WRAPPERS
def late_names():
    """Names with detectors after KMDF, with TAIL_600 after the record 0090 forms."""
    return frozenset(LATE_600) | frozenset(TAIL_600) | {name for _, name, _, _ in XP98_LATE_FORMS}


def tier600(folder=HERE):
    """The 98-family names in detector order, from the alphabetized inventory."""
    path = os.path.join(folder, "wkw120list-600.txt")
    if not os.path.exists(path):
        return []
    with open(path, encoding="ascii") as f:
        names = [line.split("#", 1)[0].strip() for line in f]
    names = [name for name in names if name]
    if names != sorted(set(names)) or any(not re.fullmatch(r"[A-Za-z_]\w*", name) for name in names):
        raise ValueError("wkw120list-600.txt: expected ascending, distinct export names")
    # A record 0090 form keeps its qualified binding at its own slot.
    forms = {name.casefold() for _, name, _, _ in XP98_LATE_FORMS}
    names = [name for name in names if name.casefold() not in forms]
    # Preserve detector numbers when adding the optional eject name.
    if DEVICE_EJECT in names:
        names.remove(DEVICE_EJECT)
        names.append(DEVICE_EJECT)
    late = [name for name in LATE_600 + TAIL_600 if name in names]
    return [name for name in names if name not in late] + late


def native600(rows, names, delta=DELTA, source=TIER_SOURCE,
              conditional_source=os.path.join(HERE, "..", "kernel", "wkw120.c")):
    """Validate the tier inventory and derive its native presence by system."""
    with open(source, encoding="ascii") as f:
        text = f.read()
    tables = []
    with open(conditional_source, encoding="ascii") as f:
        conditional_text = f.read()
    for table, content in (("Wk600Exports", text), ("Wk600VersionExports", text),
                           ("WkW120Conditional600Exports", conditional_text)):
        _, start, tail = content.partition("const WK_RTL_EXPORT " + table + "[] = {")
        body, end, _ = tail.partition("\n};")
        if not start or not end:
            raise ValueError("6.00 tier: missing or incomplete " + table)
        tables.append(re.findall(r'\{ "([^"]+)",', body))
    service, version, conditional = tables
    if conditional != [DEVICE_EJECT]:
        raise ValueError("6.00 tier: unexpected CONFIGMG-dependent exports")
    service += conditional
    if len(service) != len(set(service)) or set(names) != set(service) | VERSION_600:
        raise ValueError("6.00 list differs from the shared, conditional and version exports")
    if set(version) != VERSION_600:
        raise ValueError("6.00 version table differs from the version forms")
    with open(delta, newline="", encoding="ascii") as f:
        reader = csv.DictReader(f)
        if reader.fieldnames != ["Name", "In the 45 of record 0083", "Group"]:
            raise ValueError("win7-delta.csv: unexpected columns")
        measured = list(reader)
    if len(measured) != 240 or len({r["Name"] for r in measured}) != 240:
        raise ValueError("win7-delta.csv: expected 240 distinct names")
    if any(r["In the 45 of record 0083"] not in ("yes", "no") or not r["Group"] for r in measured):
        raise ValueError("win7-delta.csv: invalid tier or group")
    tier_a = {r["Name"] for r in measured if r["In the 45 of record 0083"] == "yes"}
    if len(tier_a) != 35 or not tier_a <= set(service):
        raise ValueError("6.00 tier omits a measured tier A name")
    evidence = {r["Name"]: r for r in measured}
    for name in service:
        if name in evidence and name not in tier_a and evidence[name]["Group"] != "other" and name not in NEED_600:
            raise ValueError("6.00 tier includes an excluded group: " + name)
    native = {r["Name"]: r for r in rows if r["Module"] == "NTOSKRNL.EXE"}
    out = {}
    for name in names:
        states = tuple(native[name][system] for system in SYSTEMS_98) if name in native else ("absent",) * 3
        if any(state not in ("present", "absent") for state in states):
            raise ValueError("6.00 tier: invalid native presence for " + name)
        out[name] = states
    return out


def conditional_flags(name):
    if name in OPT_IN_FORMS_98:
        return W120_OPTION | W120_PLATFORM | W120_REFUSED
    if name in REGION_COMPOSITES_98:
        return W120_600 | W120_PLATFORM | W120_REFUSED
    return 0


def appended_flags(name):
    # The installed version needs no option, so the 98 family publishes
    # PsGetVersion without it on every edition (record 0109, section 12);
    # the option only raises what it reports.
    if name == "PsGetVersion":
        return 0
    if name in VERSION_600:
        return W120_OPTION
    if name == DEVICE_EJECT:
        return W120_600 | W120_DEVICE_EJECT
    if name == "MmBadPointer":
        return W120_600 | W120_PLATFORM | W120_REFUSED
    flags = conditional_flags(name)
    if flags:
        return flags
    return (W120_600 | (W120_WORK_EXTENDED if name in WORK_EXTENDED else 0)
            | (W120_HELD | W120_REFUSED if name in REFUSED_600_98 else 0))


def names(native=NATIVE, folder=HERE):
    """The list in order, each name numbered by position (its detector)."""
    supplied = []
    option = []
    late = []
    held = []
    debug = []
    with open(native, newline="", encoding="ascii") as f:
        for r in csv.DictReader(f):
            states = (r["State 98 FE"], r["State 98 SE"], r["State ME"])
            if r["Name"] in XP_DEBUG and any(s in SUPPLIED for s in states):
                debug.append((module_of(r["Module"]), r["Name"]))
            elif r["Name"] in FE_PLATFORM or (r["Name"] in SECURITY_PAIR and
                    r["State 98 FE"] == "none" and r["Approx"] == APPROX_FILE):
                option.append((module_of(r["Module"]), r["Name"]))
            elif any(s in SUPPLIED for s in states):
                entry = module_of(r["Module"]), r["Name"]
                # Append the XP detector after the existing extra entries.
                if entry in XP_EXTRA:
                    late.append(entry)
                else:
                    supplied.append(entry)
            elif any(s == "none" for s in states) and (
                    r["Approx"] == APPROX_FILE or r["Name"] in REFUSED_98):
                entry = module_of(r["Module"]), r["Name"]
                if entry in XP_EXTRA:
                    late.append(entry)
                else:
                    option.append(entry)
            elif r["Name"] in REFUSED_98:
                held.append((module_of(r["Module"]), r["Name"]))
    supplied.sort(key=lambda mn: (MODULES.index(mn[0]), mn[1]))
    option.sort(key=lambda mn: (MODULES.index(mn[0]), mn[1]))
    out = []
    for module, name in supplied:
        out.append({
            "module": module,
            "library": "WKW120.SYS",
            "init": "WkW120Initialize",
            "name": name,
            "detect": len(out) + 1,
            "flags": (W120_HELD if name in WAIT_READING or name in REFUSED_98 else 0)
                     | (W120_PLATFORM if name in PLATFORM else 0)
                     | (W120_REMOVE_LOCK if name in REMOVE_LOCK else 0),
            "requires": REQUIRES_ABSENT.get(name),
        })
    for module, name in option:
        out.append({
            "module": module,
            "library": "WKW120.SYS",
            "init": "WkW120Initialize",
            "name": name,
            "detect": len(out) + 1,
            "flags": (W120_PLATFORM if name in FE_PLATFORM else W120_FE_OPTION if name in SECURITY_PAIR else W120_OPTION)
                     | (W120_HELD if name in REFUSED_98 else 0)
                     | (W120_PLATFORM if name in RESERVED_MAPPING_98 else 0),
            "requires": REQUIRES_ABSENT.get(name),
        })
    seen = set((r["module"], r["name"], r["library"]) for r in out)
    for module, library, init, name in sorted(extra(folder) if folder else [], key=lambda x: (x[1], x[0], x[3])):
        if (module, name, library) in seen:
            raise SystemExit("wkw120list: %s %s twice" % (module, name))
        seen.add((module, name, library))
        out.append({"module": module, "library": library, "init": init, "name": name,
                    "detect": len(out) + 1, "flags": 0, "requires": None})
    if folder:
        late.extend(("ntoskrnl.exe", name) for name in XP_9X_DATA + XP_9X_RTL_VERSION)
        late.extend(XP_9X_BUS)
        late.extend(("ntoskrnl.exe", name) for name in XP_OWNED_MEMORY)
    def append_xp(xp_names, first=None):
        for module, name in xp_names:
            if (module, name) not in late or (folder and name in VERSION_600):
                continue
            key = module, name, "WKW120.SYS"
            if key in seen:
                raise SystemExit("wkw120list: %s %s twice" % (module, name))
            seen.add(key)
            if first is None:
                detect = len(out) + 1
            else:
                detect, first = first, first + 1
            out.append({"module": module, "library": "WKW120.SYS", "init": "WkW120Initialize",
                        "name": name, "detect": detect,
                        "requires": XP_MEMORY_PAIRS.get(name),
                        "flags": W120_XP_EXTRA | (W120_CX8 if name == "ExfInterlockedCompareExchange64" else 0)
                | (W120_OPTION if name in XP_OPTION or name in XP_OWNED_MEMORY or (module, name) in XP_9X_BUS else 0)
                | (W120_HELD if name in REFUSED_98 or name in XP_CONTIGUOUS else 0)
                | (W120_CONTROLLER if name in XP_CONTROLLERS else 0)
                | (W120_SE_LATER if name in XP_CONTROLLERS + XP_MEMORY + XP_9X_VERSION + XP_9X_FRAMES + XP_NLS_OEM or name == "HalMakeBeep" else 0)})

    append_xp(XP_EXTRA[:len(LEGACY_XP_EXTRA)])
    for module, name, _, _ in XP98_FORMS:
        key = module, name, "WKW120.SYS"
        if key in seen:
            raise SystemExit("wkw120list: %s %s twice" % (module, name))
        seen.add(key)
        out.append({"module": module, "library": "WKW120.SYS", "init": "WkW120Initialize",
                    "name": name, "detect": len(out) + 1, "requires": None,
                    "flags": W120_XP_EXTRA | (W120_RANGE if name in XP98_RANGES else 0)
            | (W120_SCOPED if name in XP98_SCOPED - XP98_FE_PUBLISHED else 0)
            | (W120_HELD if name in REFUSED_98 else 0)})
    # Preserve existing detector IDs when a refused row needs detection
    # despite having no supplement implementation or known absence.
    for module, name in XP98_HELD + tuple(sorted(held)):
        key = module, name, "WKW120.SYS"
        if key in seen:
            raise SystemExit("wkw120list: %s %s twice" % (module, name))
        seen.add(key)
        out.append({"module": module, "library": "WKW120.SYS", "init": "WkW120Initialize",
                    "name": name, "detect": len(out) + 1, "requires": None,
                    "flags": W120_HELD | (W120_XP_EXTRA if (module, name) in XP98_HELD else 0)})
    # Keep the boot wrapper's detector ahead of newly held names.
    tail = [(module, name, W120_SCOPED)
            for module, name, _, _ in xp98_wrappers(seen)]
    tail += [(module, name, 0) for module, name, _, _ in XP98_FORM_TAIL]
    for module, name, flags in tail:
        key = module, name, "WKW120.SYS"
        if key in seen:
            raise SystemExit("wkw120list: %s %s twice" % (module, name))
        seen.add(key)
        out.append({"module": module, "library": "WKW120.SYS", "init": "WkW120Initialize",
                    "name": name, "detect": len(out) + 1, "requires": None,
                    "flags": W120_XP_EXTRA | flags})
    # Append after all existing detectors. A name shared with 1.20 keeps
    # its original detector and table slot; the library selects the form.
    tier = tier600(folder) if folder else []
    for row in out:
        if row["library"] != "WKW120.SYS" or row["module"] != "ntoskrnl.exe":
            continue
        if row["name"] in ("IoQueueWorkItem", "IoFreeWorkItem"):
            row["flags"] |= W120_WORK_QUEUE
        elif row["name"] == "IoAllocateWorkItem":
            row["flags"] |= W120_WORK_ALLOC
        if row["name"] in tier:
            if row["name"] in VERSION_600:
                row["flags"] = appended_flags(row["name"])
            tier.remove(row["name"])
    late600 = [name for name in tier if name in LATE_600]
    tail600 = [name for name in tier if name in TAIL_600]
    for name in tier:
        if name in late600 or name in tail600:
            continue
        out.append({"module": "ntoskrnl.exe", "library": "WKW120.SYS", "init": "WkW120Initialize",
                    "name": name, "detect": len(out) + 1,
                    "flags": appended_flags(name), "requires": None})
    # Keep the existing 1.20 and 6.00 detector numbers stable.
    for module, name in sorted(debug):
        out.append({"module": module, "library": "WKW120.SYS", "init": "WkW120Initialize",
                    "name": name, "detect": len(out) + 1, "flags": W120_XP_EXTRA, "requires": None})
    # The KMDF detectors number on from the ordinary ones (kmdf_names).
    after_kmdf = len(out) + len(kmdf_detected())
    for number, name in enumerate(late600, after_kmdf + 1):
        out.append({"module": "ntoskrnl.exe", "library": "WKW120.SYS", "init": "WkW120Initialize",
                    "name": name, "detect": number,
                    "flags": appended_flags(name), "requires": None})
    # The XP names added after the late 6.00 names were numbered follow
    # them, so that no 6.00, debug or KMDF detector moves.
    append_xp(XP_EXTRA[len(LEGACY_XP_EXTRA):], after_kmdf + len(late600) + 1)
    # The record 0090 forms follow every existing detector.
    for module, name, _, _ in XP98_LATE_FORMS:
        key = module, name, "WKW120.SYS"
        if key in seen:
            raise SystemExit("wkw120list: %s %s twice" % (module, name))
        seen.add(key)
        out.append({"module": module, "library": "WKW120.SYS", "init": "WkW120Initialize",
                    "name": name, "detect": out[-1]["detect"] + 1,
                    "flags": W120_XP_EXTRA, "requires": None})
    # The TAIL_600 names (record 0086 amendment 8, record 0083 section 10) follow every earlier detector.
    for name in tail600:
        out.append({"module": "ntoskrnl.exe", "library": "WKW120.SYS", "init": "WkW120Initialize",
                    "name": name, "detect": out[-1]["detect"] + 1,
                    "flags": appended_flags(name), "requires": None})
    # Apply the same gate whether the detector was tracked or appended.
    for row in out:
        if row["library"] == "WKW120.SYS" and row["module"] == "ntoskrnl.exe":
            row["flags"] |= conditional_flags(row["name"])
    # A refused name stays held (refused at load, logged) but is outside the
    # completeness gate; a question 502 hold is not marked and still counts.
    for row in out:
        if row["flags"] & W120_HELD and row["name"] not in WAIT_READING and (
                row["name"] in REFUSED_98 | REFUSED_600_98 or (row["module"], row["name"]) in XP98_HELD):
            row["flags"] |= W120_REFUSED
    for name in THREAD_GROUP:
        out.append({"module": "ntoskrnl.exe", "library": "WKW120.SYS", "init": "WkW120Initialize",
                    "name": name, "detect": 0, "requires": None, "flags": W120_THREAD_GROUP})
    # The level name, its own entry at the end of the list (0042, sections
    # 4.2 and 4.6): no detector. The tier marker lets the VxD commit the
    # opted-in tier for a complete set without publishing the level name.
    out.append({
        "module": "ntoskrnl.exe",
        "library": "WKW120.SYS",
        "init": "WkW120Initialize",
        "name": "IoIsWdmVersionAvailable",
        "detect": 0,
        "flags": W120_LEVEL,
        "requires": None,
        "separate": True,
    })
    for name in FORMAT_REPLACEMENTS:
        out.append({"module": "ntoskrnl.exe", "library": "WKW120.SYS", "init": "WkW120Initialize",
                    "name": name, "detect": 0, "requires": None, "flags": W120_REPLACE,
                    "separate": True})
    return out


def requires_index(module_names, requires):
    """The index within a module's names of the required name."""
    if requires is None:
        return -1
    return module_names.index(requires)


def kmdf_detected():
    """The KMDF names that have detectors, in detector order."""
    with open(KMDF_SOURCE, encoding="ascii") as f:
        source = f.read().split("WkKmdfExports[] = {", 1)[1].split("};", 1)[0]
    detected = re.findall(r'\{ "([^"]+)",', source)
    detected += ["KeSetTargetProcessorDpc", "MmLockPagableSectionByHandle",
                 "IoReleaseRemoveLockAndWaitEx", "IoRequestDeviceEject"]
    return detected


def ordinary_detector(row):
    """A detector numbered before the KMDF ones: neither a late 6.00 name nor
    an XP name appended after them."""
    return row["name"] not in late_names() and \
        (row["module"], row["name"]) not in XP_EXTRA[len(LEGACY_XP_EXTRA):]


def kmdf_names(rows):
    detected = kmdf_detected()
    # These names need the option's forms even when the system exports them.
    override = {"PsGetVersion", "ZwLoadDriver", "ZwQueryValueKey", "ZwUnloadDriver"}
    # Absent from all three 98-family catalogs. No detector number is needed.
    without_detector = override | {"RtlCaptureStackBackTrace"}
    first = max(row["detect"] for row in rows if ordinary_detector(row))
    numbers = {name: number for number, name in enumerate(detected, first + 1)}
    return [
        {"module": "ntoskrnl.exe", "name": name, "detect": 0 if name in override else numbers.get(name, 0),
         "flags": 0}
        for name in sorted(numbers.keys() | without_detector)
    ]


def emit(rows, out, kmdf=()):
    """Write the C source of the tables to the file out."""
    by_key = {}
    order = []
    separate = 0
    for row in rows:
        if row["flags"] & W120_THREAD_GROUP:
            key = ("thread-group",)
        elif row.get("separate"):
            separate += 1
            key = ("separate", separate)
        else:
            key = (row["module"], row["library"], row["init"], bool(row["flags"] & W120_600))
        if key not in by_key:
            by_key[key] = []
            order.append(key)
        by_key[key].append(row)
    lines = [
        "/* Generated from docs/testing/wdm-120-surface/native.csv by",
        " * src/installer/wkw120list.py (design records 0041, section 7, and",
        " * 0042, sections 4.2 and 4.3).",
        " * Do not edit. */",
        '#include "wkw120vxd.h"',
        "",
    ]
    entries = []
    for number, key in enumerate(order):
        group = by_key[key]
        module = group[0]["module"]
        library = group[0]["library"]
        init = group[0]["init"]
        var = "wkNames%d" % number
        lines.append("static const WKW120_NAME %s[] = {" % var)
        # A group's names in ascending order (record 0039, section 3.5), the
        # option names among the default ones; each keeps its detector.
        group = sorted(group, key=lambda g: g["name"])
        mod_names = [g["name"] for g in group]
        for g in group:
            req = requires_index(mod_names, g["requires"])
            lines.append('    { "%s", %d, %d, %d },' % (g["name"], g["detect"], g["flags"], req))
        lines.append("};")
        lines.append("")
        entries.append((module, library, init, var, len(group)))
    lines.append("const WKW120_ENTRY WkW120Entries[] = {")
    for module, library, init, var, count in entries:
        lines.append('    { "%s", "%s", %s, %s, %d },' % (module, library, '"%s"' % init if init else "0", var, count))
    lines.append("};")
    lines.append("const unsigned short WkW120EntryCount = %d;" % len(entries))
    if kmdf:
        lines.append("const WKW120_NAME WkW120KmdfNames[] = {")
        for row in kmdf:
            lines.append('    { "%s", %d, 0, -1 },' % (row["name"], row["detect"]))
        lines.append("};")
        lines.append("const unsigned short WkW120KmdfNameCount = %d;" % len(kmdf))
    lines.append("")
    text = "".join(line + "\r\n" for line in lines)
    with open(out, "w", encoding="ascii", newline="") as f:
        f.write(text)


def main(argv):
    if argv[1:] == ["selftest"]:
        return selftest()
    if len(argv) != 2:
        print(__doc__.split("\n\n")[1])
        return 1
    rows = names()
    kmdf = kmdf_names(rows)
    emit(rows, argv[1], kmdf)
    # The Win32 build writes wkw120names.c in msvc-obj and packages the
    # detector images in the neighboring detect directory. Keep the
    # ordinary detector numbering stable for the existing tier.
    object_dir = os.path.dirname(os.path.abspath(argv[1]))
    if os.path.basename(object_dir) == "msvc-obj" and os.path.basename(argv[1]) == "wkw120names.c":
        sys.path.insert(0, HERE)
        import mkdetect
        mkdetect.write_kmdf(os.path.join(os.path.dirname(object_dir), "detect"), kmdf)
    return 0


def selftest():
    import hashlib
    import tempfile
    from unittest.mock import patch
    with tempfile.TemporaryDirectory() as t:
        n = os.path.join(t, "native.csv")
        with open(n, "w", newline="") as f:
            f.write("Module,Name,98 FE,98 SE,ME,2000 RTM,2000 SP1,2000 SP3,2000 SP4,"
                    "Kind,Over,Tree,State 98 FE,State 98 SE,State ME,State 2000,Why,Approx\r\n"
                    "NTOSKRNL.EXE,KeTestHeld,absent,absent,absent,present,present,present,present,"
                    "system-object,-,kernel/c.c,exact,exact,exact,-,why,-\r\n"
                    "NTOSKRNL.EXE,IoReleaseRemoveLockAndWaitEx,absent,absent,absent,present,present,present,present,"
                    "portable,-,kernel/d.c,exact,none,none,-,why,-\r\n"
                    "NTOSKRNL.EXE,IoAcquireRemoveLockEx,absent,present,present,present,present,present,present,"
                    "portable,-,kernel/d.c,exact,-,-,-,why,-\r\n"
                    "HAL.DLL,KeFlushWriteBuffer,absent,absent,absent,present,present,present,present,"
                    "portable,-,kernel/b.c,exact,exact,exact,-,why,-\r\n"
                    "NTOSKRNL.EXE,KeNone,absent,absent,absent,absent,absent,absent,absent,"
                    "system-object,-,-,none,none,none,none,why,kernel/wkw120opt.c\r\n")
        with patch.dict(globals(), WAIT_READING={"KeTestHeld"}, XP98_FORMS=(), XP98_LATE_FORMS=(), XP98_WRAPPERS=(),
                        XP98_HELD=(), XP98_FORM_TAIL=()):
            got = names(n, None)
        want = [
            ("ntoskrnl.exe", "IoAcquireRemoveLockEx", 1, W120_REMOVE_LOCK, None),
            ("ntoskrnl.exe", "IoReleaseRemoveLockAndWaitEx", 2, W120_REMOVE_LOCK, "IoAcquireRemoveLockEx"),
            ("ntoskrnl.exe", "KeTestHeld", 3, W120_HELD, None),
            ("hal.dll", "KeFlushWriteBuffer", 4, 0, None),
            ("ntoskrnl.exe", "KeNone", 5, W120_OPTION, None),
        ] + [("ntoskrnl.exe", name, 0, W120_THREAD_GROUP, None) for name in THREAD_GROUP] + [
            ("ntoskrnl.exe", "IoIsWdmVersionAvailable", 0, W120_LEVEL, None),
        ] + [("ntoskrnl.exe", name, 0, W120_REPLACE, None) for name in FORMAT_REPLACEMENTS]
        if [(g["module"], g["name"], g["detect"], g["flags"], g["requires"]) for g in got] != want:
            return "synthetic names %r != %r" % (
                [(g["module"], g["name"], g["detect"], g["flags"], g["requires"]) for g in got], want)
        errors = []
        with patch.dict(globals(), XP98_FORMS=(), XP98_LATE_FORMS=(), XP98_WRAPPERS=(), XP98_HELD=(("hal.dll", "KeFlushWriteBuffer"),)):
            try:
                names(n, None)
            except SystemExit as error:
                if str(error) != "wkw120list: hal.dll KeFlushWriteBuffer twice":
                    return str(error)
            else:
                errors.append("a held XP name duplicated an existing row")
        with open(n, "a", newline="") as f:
            f.write("NTOSKRNL.EXE,KeTestNative,present,present,present,present,present,present,present,"
                    "system-object,-,-,-,-,-,-,why,-\r\n")
        with patch.dict(globals(), REFUSED_98={"KeTestNative"}, XP98_FORMS=(), XP98_LATE_FORMS=(), XP98_WRAPPERS=(), XP98_HELD=()):
            refused = [g for g in names(n, None) if g["name"] == "KeTestNative"]
        if len(refused) != 1 or not refused[0]["detect"] or not refused[0]["flags"] & W120_HELD:
            errors.append("a native-only refused row lost its held detector")
        if errors:
            return "\n".join(errors)
        out = os.path.join(t, "out.c")
        emit(got, out)
        with open(out, newline="", encoding="ascii") as f:
            text = f.read()
        if "\r\n" not in text or "\n" in text.replace("\r\n", ""):
            return "the emitted C is not CRLF"
        if '    { "IoReleaseRemoveLockAndWaitEx", 2, 2048, 0 },' not in text:
            return "the split name's Requires index is missing"
        if text.index('{ "KeNone", 5') > text.index('{ "KeTestHeld", 3'):
            return "the option name is not in ascending order among the default names"
        if '    { "KeTestHeld", 3, 1, -1 },' not in text:
            return "the synthetic held name's flag is missing"
        if '    { "KeNone", 5, 2, -1 },' not in text:
            return "the option name's flag is missing"
        if '    { "IoIsWdmVersionAvailable", 0, 4, -1 },' not in text:
            return "the level entry must carry the withholding flag"
        if ('const unsigned short WkW120EntryCount = %d;' % (4 + len(FORMAT_REPLACEMENTS))) not in text:
            return "entry count missing"
        with patch.dict(globals(), XP98_LATE_FORMS=()):
            if not ordinary_detector({"module": "ntoskrnl.exe", "name": "ExUuidCreate"}):
                return "a removed late form still affects ordinary detector classification"
        with open(os.path.join(t, "wkw120list-600.txt"), "w", encoding="ascii") as f:
            f.write("ExUuidCreate\nRtlLargeIntegerDivide\n")
        for _, name, _, _ in XP98_LATE_FORMS:
            matches = [row for row in names(n, t) if row["name"] == name]
            if len(matches) != 1 or matches[0]["flags"] != W120_XP_EXTRA:
                return "a late XP form was also emitted in the 6.00 tier: " + name
        thread_row = '    { "ntoskrnl.exe", "WKW120.SYS", "WkW120Initialize", wkNames2, 10 },'
        level_row = '    { "ntoskrnl.exe", "WKW120.SYS", "WkW120Initialize", wkNames3, 1 },'
        if thread_row + "\r\n" + level_row not in text:
            return "the complete thread override table must immediately precede the level"
        thread_names = text.split("wkNames2[] = {", 1)[1].split("};", 1)[0]
        if re.findall(r'"([^"]+)"', thread_names) != list(THREAD_GROUP):
            return "the thread table is incomplete or out of order"
        # A further entry from a list file: numbered on, its own library, no
        # initializer; the two replacements stay last.
        with open(os.path.join(t, "wkw120list-sample.txt"), "w") as f:
            f.write("# Further module fixture\nsample.sys SAMPLE.SYS - SampleExport\n")
        got = names(n, t)
        sample = [g for g in got if g["library"] == "SAMPLE.SYS"]
        if [(g["module"], g["library"], g["init"], g["detect"]) for g in sample] != [("sample.sys", "SAMPLE.SYS", None, 6)]:
            return "the further entry %r" % sample
        if [row["name"] for row in got[-1-len(FORMAT_REPLACEMENTS):]] != ["IoIsWdmVersionAvailable", *FORMAT_REPLACEMENTS]:
            return "the replacement must still follow the level entry"
        emit(got, out)
        with open(out, newline="", encoding="ascii") as f:
            text = f.read()
        if '    { "sample.sys", "SAMPLE.SYS", 0, wkNames2, 1 },' not in text:
            return "the further entry's table"
        with open(os.path.join(t, "wkw120list-bad.txt"), "w") as f:
            f.write("sample.sys SAMPLE.SYS\n")
        try:
            names(n, t)
        except SystemExit:
            pass
        else:
            return "a short line taken"
    # The first 75 detector IDs are stable. Target change uses its old
    # slot but needs the option and image hold. Check the 74 defaults
    # (73 under ntoskrnl.exe and KeFlushWriteBuffer under hal.dll), then
    # the other option names,
    # then the level entry (0041, section 7; 0042, sections 4.2 and 4.3).
    real = names(NATIVE, None)
    extended = names()
    tier = tier600()
    with tempfile.TemporaryDirectory() as t:
        bad = os.path.join(t, "wdm600.c")
        with open(bad, "w", encoding="ascii") as f:
            f.write('const WK_RTL_EXPORT Wk600Exports[] = {\n};\n')
        try:
            native600([], tier, source=bad)
        except ValueError as error:
            if "Wk600VersionExports" not in str(error):
                return "the missing version table was not identified"
        else:
            return "a missing version table was accepted"
    old = {g["name"] for g in extended if 0 < g["detect"] < 189}
    new = [g for g in extended if 189 <= g["detect"] <= 278]
    last_late600 = 308 + len(LATE_600)
    lane = [(g["module"], g["name"]) for g in extended
            if g["detect"] > last_late600 and g["name"] not in late_names()]
    if lane != [p for p in XP_EXTRA[len(LEGACY_XP_EXTRA):] if p[1] not in VERSION_600]:
        return "lane additions move a v1.3 detector or differ from the XP inventory"
    if old & set(tier) != {"KeAreApcsDisabled"}:
        return "unexpected overlap of the 6.00 tier with the existing list"
    previous = [name for name in tier if name not in old and name != DEVICE_EJECT and name not in LATE_600 + TAIL_600]
    if [g["name"] for g in new] != previous + [DEVICE_EJECT]:
        return "the appended 6.00 tier differs from its inventory or moves an existing detector"
    debug = [g for g in extended if 278 < g["detect"] <= 278 + len(XP_DEBUG)]
    if [(g["name"], g["detect"], g["flags"]) for g in debug] != [
            (name, number, W120_XP_EXTRA) for number, name in enumerate(sorted(XP_DEBUG), 279)]:
        return "the XP debug detectors must follow the 6.00 tier"
    late = [g for g in extended if 278 + len(XP_DEBUG) < g["detect"] <= 308 + len(LATE_600)]
    kmdf_extended = {row["name"]: row["detect"] for row in kmdf_names(extended) if row["detect"]}
    # The exact numbers: the KMDF detectors keep 284 to 308, the late names follow.
    if sorted(kmdf_extended.values()) != list(range(284, 309)) or \
            kmdf_extended.get("KeSetSystemAffinityThread") != 284 or \
            kmdf_extended.get("IoRequestDeviceEject") != 308:
        return "a late 6.00 name moved the KMDF detectors"
    if [(g["name"], g["detect"], g["flags"]) for g in late[:len(LATE_600)]] != [
            (name, number, W120_600) for number, name in enumerate(LATE_600, 309)]:
        return "the late 6.00 detectors must follow the KMDF detectors"
    first_form = last_late600 + len(lane) + 1
    first_tail = first_form + len(XP98_LATE_FORMS)
    forms = [g for g in extended if first_form <= g["detect"] < first_tail]
    if [(g["module"], g["name"], g["detect"], g["flags"], g["requires"]) for g in forms] != [
            (module, name, number, W120_XP_EXTRA, None)
            for number, (module, name, _, _) in enumerate(XP98_LATE_FORMS, first_form)]:
        return "the record 0090 forms must follow all existing detectors"
    tail = [g for g in extended if g["detect"] >= first_tail]
    if [(g["name"], g["detect"], g["flags"]) for g in tail] != [
            (name, number, appended_flags(name))
            for number, name in enumerate((n for n in TAIL_600 if n in tier), first_tail)]:
        return "phase 1 moved an existing detector or has the wrong flags"
    if not new:
        return "the appended 6.00 tier is empty"
    if new[-1]["flags"] != (W120_600 | W120_DEVICE_EJECT) or new[-1]["detect"] != 278:
        return "device eject lacks its level or CONFIGMG gate flag"
    if new[0]["detect"] != 189 or extended[-1-len(FORMAT_REPLACEMENTS)]["flags"] != W120_LEVEL:
        return "the 6.00 tier changed an existing detector or moved the level entry"
    if any(g["flags"] != appended_flags(g["name"]) for g in new):
        return "the appended detectors have the wrong level or family flags"
    queues = [g for g in extended if g["flags"] & W120_WORK_QUEUE]
    if [g["name"] for g in queues] != ["IoFreeWorkItem", "IoQueueWorkItem"]:
        return "the legacy queue detector has no native binding flag"
    xp = [g for g in extended if g["name"] == "HalSetBusData"]
    if len(xp) != 1 or (xp[0]["module"], xp[0]["flags"], xp[0]["detect"]) != ("hal.dll", W120_XP_EXTRA, 127):
        return "the XP HAL detector is missing or changed"
    memory = {row["name"]: row for row in names() if row["name"] in XP_OWNED_MEMORY}
    for name in XP_OWNED_MEMORY:
        partner = XP_MEMORY_PAIRS.get(name)
        flags = W120_XP_EXTRA | W120_OPTION | (W120_HELD if name in XP_CONTIGUOUS else 0)
        if name not in memory or memory[name]["flags"] != flags or memory[name]["requires"] != partner:
            return "the opted-in 98 memory detector differs for " + name
    defaults = [g for g in real if 0 < g["detect"] <= 75 and not (g["flags"] & W120_OPTION)]
    nt = [g for g in defaults if g["module"] == "ntoskrnl.exe"]
    hal = [g for g in defaults if g["module"] == "hal.dll"]
    if len(nt) != 73 or len(hal) != 1 or hal[0]["name"] != "KeFlushWriteBuffer":
        return "the default list is %d ntoskrnl and %d hal, expected 73 and 1" % (len(nt), len(hal))
    target = [g for g in real if g["name"] in OPT_IN_FORMS_98]
    if [(g["detect"], g["flags"]) for g in target] != [(22, W120_OPTION | W120_PLATFORM | W120_REFUSED)]:
        return "target change must retain detector 22 and require the option and platform binding"
    if [g["detect"] for g in defaults] != [i for i in range(1, 76) if i != 22]:
        return "the default detectors are not numbered 1 to 75 excluding target change"
    # The image-hold form and the four reserved mappings (record 0109).
    option_only = {g["name"] for g in extended
                   if g["flags"] & (W120_OPTION | W120_PLATFORM) == (W120_OPTION | W120_PLATFORM)}
    if option_only != OPT_IN_FORMS_98 | RESERVED_MAPPING_98:
        return "the image-hold forms and reserved mappings must be option-only platform bindings"
    held = sorted(g["name"] for g in names() if g["flags"] & W120_HELD)
    if held != sorted(REFUSED_98 | REFUSED_600_98 | set(XP_CONTIGUOUS) | {name for _, name in XP98_HELD}) or WAIT_READING:
        return "unexpected held names: %r" % held
    if sorted(g["name"] for g in names() if g["flags"] & W120_REFUSED) != sorted(
            (set(held) - set(XP_CONTIGUOUS)) | REGION_COMPOSITES_98 | OPT_IN_FORMS_98 | {"MmBadPointer"}):
        return "a refused name is not marked outside the completeness gate"
    if {g["name"] for g in defaults if g["flags"] & W120_REMOVE_LOCK} != REMOVE_LOCK:
        return "the four remove-lock forms must share the family flag"
    split = [g for g in defaults if g["requires"] is not None and not g["flags"] & W120_PLATFORM]
    if [(g["name"], g["requires"]) for g in split] != [("IoReleaseRemoveLockAndWaitEx", "IoAcquireRemoveLockEx")]:
        return "the split names are %r" % [(g["name"], g["requires"]) for g in split]
    option = [g for g in real if g["detect"] >= 76 and
              not g["flags"] & W120_XP_EXTRA and g["library"] == "WKW120.SYS"]
    if [g["detect"] for g in option] != list(range(76, 76 + len(option))):
        return "the option detectors are not numbered on from 76"
    if len(option) != 50:
        return "the option names are %d, not 50" % len(option)
    for name in PLATFORM:
        row = next(g for g in real if g["name"] == name)
        if row["flags"] != W120_PLATFORM or row["requires"] != REQUIRES_ABSENT[name]:
            return "invalid platform gate for %s" % name
    for name in RESERVED_MAPPING_98:
        row = next(g for g in real if g["name"] == name)
        if row["flags"] != W120_PLATFORM | W120_OPTION:
            return "invalid reserved mapping platform gate for %s" % name
    late = real[-len(FORMAT_REPLACEMENTS):]
    if [(g["name"], g["detect"], g["flags"], g["separate"]) for g in late] != [
            (name, 0, W120_REPLACE, True) for name in FORMAT_REPLACEMENTS]:
        return "the default replacements must follow the level and have no detectors"
    level = real[-1-len(FORMAT_REPLACEMENTS)]
    if (level["module"], level["name"], level["detect"], level["flags"]) != ("ntoskrnl.exe", "IoIsWdmVersionAvailable", 0, W120_LEVEL):
        return "the level entry %r" % level
    kmdf = kmdf_names(real)
    # Freeze the detector/module/name mapping from before record 0137.
    # New detectors can follow 329 without changing this contract.
    legacy = sorted((row["detect"], row["module"], row["name"])
                    for row in extended + kmdf_names(extended) if 0 < row["detect"] <= 329)
    digest = hashlib.sha256("".join("%d %s %s\n" % row for row in legacy).encode("ascii")).hexdigest()
    if digest != "c39c7c2c819960f3aade8528d876666c8bcadaaa3f046bace815efaa9ff73b82":
        return "a legacy detector changed number, module or name"
    overrides = {row["name"] for row in kmdf if row["detect"] == 0}
    if overrides != {"PsGetVersion", "RtlCaptureStackBackTrace", "ZwLoadDriver", "ZwQueryValueKey", "ZwUnloadDriver"}:
        return "the KMDF override set is %r" % sorted(overrides)
    added = {row["name"]: row["detect"] for row in kmdf}
    last = max(row["detect"] for row in real if ordinary_detector(row))
    expected = ("KeNumberProcessors", "KeQueryActiveProcessors",
                "KeSetTargetProcessorDpc", "MmLockPagableSectionByHandle",
                "IoReleaseRemoveLockAndWaitEx", "IoRequestDeviceEject")
    if len(kmdf) != 30 or [added.get(name) for name in expected] != list(range(last + 20, last + 26)):
        return "the KMDF processor, section-lock, remove-lock or eject detectors are missing or renumbered"
    # Every emitted group of the tracked list strictly ascending, the option
    # names among the default ones.
    with tempfile.TemporaryDirectory() as t:
        out = os.path.join(t, "out.c")
        emit(real, out, kmdf)
        with open(out, newline="", encoding="ascii") as f:
            text = f.read()
    for block in text.split("static const WKW120_NAME ")[1:]:
        got = [line.split('"')[1] for line in block.split("};")[0].splitlines() if line.startswith('    { "')]
        if any(a >= b for a, b in zip(got, got[1:])):
            return "an emitted group is not strictly ascending"
    print("wkw120list selftest passed")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
