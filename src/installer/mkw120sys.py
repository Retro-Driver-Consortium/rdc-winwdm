"""Generates WKW120.SYS's export and import tables (design record 0041,
sections 3 and 10; design record 0039, section 3.4; design record 0042,
section 4.9).

Reads docs/testing/wdm-120-surface/native.csv (the per-name native table:
each exported name, its State on the four families, its Over names and its
Tree) and src/kernel/wkw120.common (401 catalog pairs), and
writes, into build/W120/:

  wkw120x.asm     one jump thunk _W120X_<Name> per exported function.
                  The jump preserves the calling convention and goes to
                  the indexed target or a guarded platform entry point.
  wkw120.def      the export directory: each name as Name=W120X_<Name>, the
                  private exports WkW120Initialize, WkW120SetOptions,
                  WkW120SetRegisteredLevel, WkW120SetSystemLookup,
                  WkW120AvsAddress, WkW120BuildUsbRequest, WkW120UsbdValidate,
                  WkW120UsbdGetRegistryKeyValue,
                  WkW120SetPortClsFactory and W120_PcNewInterruptSync
                  by their decorated names, and no ordinals, so that the
                  2000 stub's import library binds every name by name.
                  The 98-family VxD registers W120_PcNewInterruptSync as
                  the option's PortCls alias.
  wkw120tab.c     _W120Target, the table of (name, Form, In2000, Approx,
                  Override) that WkW120Initialize fills _W120Target from
                  (Form 1 a form of wkw120.c, Form 0 a name looked up in the
                  portable export tables, Form 2 no form but the
                  approximation; Approx bit 1 the approximation of
                  wkw120opt.c serving the 98 family, bit 2 an option name on
                  2000; Override a name of the 2000 stub's override set), the
                  count, and whether the 2000 opted-in set is complete
  wkw120-sets.txt the binding sets of design record 0042, section 4.6: per
                  system, each name bound by default and with the option,
                  and its implementation, and whether the opted-in set is
                  complete
  wkw120-exports.txt  one exported name a line, the list the VxD's list
                  generator checks against
  wkw120imp.asm   extern __imp__<Name> for each boot import and the table
                  of { name string, module index, the import slot } the
                  98-family lookup reads each bound address from
  ntoskrnl.def, hal.def   import-library .def files, LIBRARY and EXPORTS the
                  undecorated names, for build_msvc.py's lib_def

The names recorded none on a system with an approximation (native.csv's
Approx, src/kernel/wkw120opt.c) are exported too (design record 0042,
section 4.3), and so is the level name IoIsWdmVersionAvailable (section
4.2). The names the 2000 override groups of design record 0041, section
4.4, give on 2000 alone are forms of wkw120.c answered on 2000, marked
In2000, and served on the 98 family by their approximation; they and the
override names native.csv does not carry (present on 2000) are exported
for the 2000 stub's override table, marked Override, the latter never in
the VxD's 98-family list.
Every Over name of an exported name must be in the boot import set.

The binding sets are checked as they are written: every name of every set
exported, the default bindings kept unchanged by the option, no held name
(question 502) bound on a 98-family system, and a set marked complete only
where every absent name is bound.

The self-test checks the files and refusals from synthetic inputs, including
an excluded boot dependency. It also checks the tracked catalog's reduced
boot import set and tests the linked-image rules with synthetic images.

The linked image is held to the list (design record 0042, section 4.6):
--check-image reads the export directory of the WKW120.SYS the build
linked and requires exactly the listed names and the private exports.
It also requires one import descriptor per module and verifies that the
loader binds every IAT slot (design record 0041, section 3.2).

Usage, from src/:
  python3 installer/mkw120sys.py [--native CSV] [--common FILE] [--out DIR]
  python3 installer/mkw120sys.py --check-image IMAGE [--out DIR]
  python3 installer/mkw120sys.py selftest      (or --self-test)

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import argparse
import csv
import os
import re
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
try:
    import wkw120list
    from wkw120list import (SNPRINTF, FORMAT_REPLACEMENTS, XP_DEBUG, PLATFORM, REFUSED_98, RESERVED_MAPPING_98, WMI_CONSUMERS_98,
                            XP98_FORMS, XP98_HELD, XP98_FORM_TAIL, XP98_LATE_FORMS,
                            XP98_RANGES, XP98_SCOPED, XP98_FE_PUBLISHED, xp98_wrappers)
finally:
    sys.path.pop(0)

SRC = os.path.dirname(HERE)
NATIVE = os.path.join(SRC, "..", "docs", "testing", "wdm-120-surface", "native.csv")
COMMON = os.path.join(SRC, "kernel", "wkw120.common")
OUT = os.path.join(SRC, "build", "W120")

STATES = ("State 98 FE", "State 98 SE", "State ME", "State 2000")
SYSTEMS = ("98 FE", "98 SE", "ME", "2000")
MODULES = ("ntoskrnl.exe", "hal.dll")
DATA_EXPORT = "MmHighestUserAddress"
# Symbol, width, initial value, writable. The VxD fills the two writable
# cells before registration. The other addresses are VMM layout constants.
DATA_EXPORTS = {
    DATA_EXPORT: ("WkW120HighestUserAddress", 4, 0x7fffffff, True),
    "MmSystemRangeStart": ("WkW120SystemRangeStart", 4, 0xc0000000, False),
    "MmUserProbeAddress": ("WkW120UserProbeAddress", 4, 0xc0000000, False),
    "KdDebuggerEnabled": ("WkW120DebuggerEnabled", 1, 0, True),
    "NlsMbOemCodePageTag": ("WkW120OemTag", 1, 0, True),
    "MmBadPointer": ("Wk600BadPointer", 4, 0, True),
}

# x86 data exports in the Windows 2000 and XP DDK import libraries.
# The boot table uses their IAT addresses even for names only used by lookup.
BOOT_DATA = {
    "ntoskrnl.exe": frozenset({
        "ExEventObjectType", "ExSemaphoreObjectType", "IoDriverObjectType",
        "IoFileObjectType", "KdDebuggerNotPresent", "KeTickCount",
        "Mm64BitPhysicalAddress", "NlsMbCodePageTag",
    }),
    "hal.dll": frozenset({"KdComPortInUse"}),
}
SUPPLIED = ("exact", "partial")

# NTKERN forwards these to WMIDRV.sys, which cannot bind at Device_Init.
# Keep the catalog pairs for comparison and omit them from the boot image
# (design record 0041, section 3.1). No supplied form calls them.
BOOT_EXCLUDED = frozenset({
    ("ntoskrnl.exe", "IoWMIAllocateInstanceIds"),
    ("ntoskrnl.exe", "IoWMIRegistrationControl"),
    ("ntoskrnl.exe", "IoWMISuggestInstanceName"),
    ("ntoskrnl.exe", "IoWMIWriteEvent"),
})

# The approximation's file (design record 0042, section 4.6) and the level
# name, which native.csv does not carry (section 4.2).
APPROX_FILE = "kernel/wkw120opt.c"
LEVEL = "IoIsWdmVersionAvailable"

# Names whose 98-family detectors must never select a supplement binding.
HELD98 = REFUSED_98

# The names of the 2000 override groups (design record 0041, section 4.4)
# whose native.csv rows are supplied on 2000 alone (State 2000 exact or
# partial, none on the 98 family): forms of wkw120.c on 2000, the
# approximation on the 98 family.
SECTION44 = frozenset(("IoFreeErrorLogEntry", "IoSetStartIoAttributes",
                       "KeAcquireInterruptSpinLock", "KeReleaseInterruptSpinLock", "MmAdvanceMdl"))

# Scoped overrides whose existing 98-family binding is still supplied.
OVERRIDE_WITH_98_FORM = frozenset(("MmMapLockedPagesSpecifyCache",))

# The override names native.csv does not carry: present on every system, so
# absent from the table. Exported for the 2000 stub only; the level name,
# also an override, is LEVEL.
OVERRIDE_EXTRA = frozenset((
    "IoConnectInterrupt", "IoDisconnectInterrupt",
    "IoStartPacket", "IoStartNextPacket", "IoStartNextPacketByKey",
    "KeInitializeDeviceQueue", "KeInsertDeviceQueue", "KeInsertByKeyDeviceQueue",
    "KeRemoveDeviceQueue", "KeRemoveByKeyDeviceQueue", "KeRemoveEntryDeviceQueue",
    "IoCreateDevice", "IoDeleteDevice",
    "IoAllocateErrorLogEntry", "IoWriteErrorLogEntry",
    "MmMapLockedPages",
))

# Keep the base private sequence before the lane additions. The .def
# and the VxD resolve these private helpers by name.
PRIVATE = (("WkW120AvsAddress", 4), ("WkW120Initialize", 0), ("WkW120SetOptions", 4),
           ("WkW120SetRegisteredLevel", 12), ("WkW120SetNativeWorkFamily", 8),
           ("WkW120SetNativeVersion", 12), ("WkW120SetSystemLookup", 4), ("WkW120HasCx8", 0),
           ("WkW120BuildUsbRequest", 8), ("WkW120SetPortClsFactory", 4),
           ("W120_PcNewInterruptSync", 20), ("WkW120Get98Anchor", 0),
           ("WkW120Set98Platform", 4), ("WkW120CanSupply98", 4),
           ("WkW120Get98IrqlTarget", 4), ("WkW600SetPlatform", 8), ("WkW120SetDeviceEject", 4),
           ("WkW120SetImageHold", 16), ("WkW120SetDeleteGuard", 4), ("W120_IoDeleteDevice98", 4),
           ("WkW120SetNativeEject", 4), ("WkW120SetDebugSink", 4),
           ("WkW120Set9xFacts", 12), ("WkW120SetSeLater", 0),
           # The z keeps it after what the loader stubs import (STUB_LAST_IMPORT).
           ("zWkW120IsFirstEdition", 0),
           ("WkW120QualifyPageQuery", 4), ("WkW120Set9xLookup", 4), ("WkW120Set9xCsd", 4),
           ("WkW120SetCmBusSource", 4), ("WkW120SetPageServices", 4),
           ("WkW120SetPciReader", 4),
           ("WkW120UsbdValidate", 20), ("WkW120UsbdGetRegistryKeyValue", 20))

# Private PE aliases only. Design record 0137, section 3.1, gives the
# Windows 2000 DDK declarations and the Zw import-library stack count.
THREAD_ABI = {
    "KeWaitForMultipleObjects": "_WkW120Thread_KeWaitForMultipleObjects@32",
    "KeWaitForSingleObject": "_WkW120Thread_KeWaitForSingleObject@20",
    "ObReferenceObjectByHandle": "_WkW120Thread_ObReferenceObjectByHandle@24",
    "ObReferenceObjectByPointer": "_WkW120Thread_ObReferenceObjectByPointer@16",
    "ObfDereferenceObject": "@WkW120Thread_ObfDereferenceObject@4",
    "ObfReferenceObject": "@WkW120Thread_ObfReferenceObject@4",
    "PsCreateSystemThread": "_WkW120Thread_PsCreateSystemThread@28",
    "PsTerminateSystemThread": "_WkW120Thread_PsTerminateSystemThread@4",
    "ZwClose": "_WkW120Thread_ZwClose@4",
    "ZwWaitForSingleObject": "_WkW120Thread_ZwWaitForSingleObject@12",
}
THREAD_PRIVATE = {
    "WkW120PrepareThreadGroup": "_WkW120PrepareThreadGroup@4",
    "WkW120ThreadActivate": "_WkW120ThreadActivate@0",
    "WkW120ThreadReady": "_WkW120ThreadReady@0",
    "WkW120ThreadControl": "_WkW120ThreadControl@8",
    "WkW120ThreadDrain": "_WkW120ThreadDrain@0",
    "WkW120ThreadAllocate": "_WkW120ThreadAllocate@8",
    "WkW120ThreadFree": "_WkW120ThreadFree@8",
}
THREAD_PRIVATE.update(("WkW120Thread_" + name, target) for name, target in THREAD_ABI.items())
CANDIDATE_THREAD_PRIVATE = {
    "WkW120SetThreadPrintLog": "_WkW120SetThreadPrintLog@4",
}
ROUTE_THREAD_PRIVATE = {
    "WkW120RouteThreadQueryV1": "_WkW120RouteThreadQueryV1@4",
    "WkW120Thread_Stopping": "_WkW120Thread_Stopping@8",
}
THREAD_BOOT = set(THREAD_ABI) | {"KeGetCurrentThread", "KeInitializeEvent", "KeSetEvent",
                                 "ExAllocatePoolWithTag", "ExFreePool", "IoGetCurrentProcess"}
THREAD_BOOT_HAL = {"KeGetCurrentIrql"}

# These 98 platform entry points have ABI-specific refusal forms. A direct
# WKW120.SYS importer can reach them even before the VxD initializes its
# target table, so their thunks jump directly to the guarded C entry.
PLATFORM_THUNK_BYTES = {
    "KeEnterCriticalRegion": 0, "KeLeaveCriticalRegion": 0,
    "MmAllocatePagesForMdl": 28, "MmFreePagesFromMdl": 4,
    "PoRegisterSystemState": 8, "PoUnregisterSystemState": 4,
}

# x86 export decorations from the XP DDK (5.1.2600.1106) wxp/i386
# ntoskrnl.lib and hal.lib symbols; result types from the wxp headers.
# In particular the Ke*InterruptSpinLock pair is stdcall, unlike the
# fastcall KeAcquireSpinLockRaiseToSynch (which is not option-only).
REFUSAL_ABI = {
    "CmRegisterCallback": ("_CmRegisterCallback@12", "status"),
    "CmUnRegisterCallback": ("_CmUnRegisterCallback@8", "status"),
    "ExAcquireSharedStarveExclusive": ("_ExAcquireSharedStarveExclusive@8", "boolean"),
    "ExConvertExclusiveToSharedLite": ("_ExConvertExclusiveToSharedLite@4", "void"),
    "ExLocalTimeToSystemTime": ("_ExLocalTimeToSystemTime@8", "void"),
    "ExReleaseResourceForThreadLite": ("_ExReleaseResourceForThreadLite@8", "void"),
    "ExSetResourceOwnerPointer": ("_ExSetResourceOwnerPointer@8", "void"),
    "ExSystemTimeToLocalTime": ("_ExSystemTimeToLocalTime@8", "void"),
    "HalGetBusDataByOffset": ("_HalGetBusDataByOffset@24", "ulong"),
    "IoAcquireRemoveLockEx": ("_IoAcquireRemoveLockEx@20", "status"),
    "IoFreeErrorLogEntry": ("_IoFreeErrorLogEntry@4", "void"),
    "IoGetInitialStack": ("_IoGetInitialStack@0", "pointer"),
    "IoGetStackLimits": ("_IoGetStackLimits@8", "void"),
    "IoInitializeRemoveLockEx": ("_IoInitializeRemoveLockEx@20", "void"),
    "IoQueryDeviceDescription": ("_IoQueryDeviceDescription@32", "status"),
    "IoReleaseRemoveLockAndWaitEx": ("_IoReleaseRemoveLockAndWaitEx@12", "void"),
    "IoReportTargetDeviceChangeAsynchronous": ("_IoReportTargetDeviceChangeAsynchronous@16", "status"),
    "IoReleaseRemoveLockEx": ("_IoReleaseRemoveLockEx@12", "void"),
    "IoSetStartIoAttributes": ("_IoSetStartIoAttributes@12", "void"),
    "IoWMIDeviceObjectToInstanceName": ("_IoWMIDeviceObjectToInstanceName@12", "status"),
    "IoWMIExecuteMethod": ("_IoWMIExecuteMethod@24", "status"),
    "IoWMIHandleToInstanceName": ("_IoWMIHandleToInstanceName@12", "status"),
    "IoWMIOpenBlock": ("_IoWMIOpenBlock@12", "status"),
    "IoWMIQueryAllData": ("_IoWMIQueryAllData@12", "status"),
    "IoWMIQueryAllDataMultiple": ("_IoWMIQueryAllDataMultiple@16", "status"),
    "IoWMIQuerySingleInstance": ("_IoWMIQuerySingleInstance@16", "status"),
    "IoWMIQuerySingleInstanceMultiple": ("_IoWMIQuerySingleInstanceMultiple@20", "status"),
    "IoWMISetNotificationCallback": ("_IoWMISetNotificationCallback@12", "status"),
    "IoWMISetSingleInstance": ("_IoWMISetSingleInstance@20", "status"),
    "IoWMISetSingleItem": ("_IoWMISetSingleItem@24", "status"),
    "KeAcquireInterruptSpinLock": ("_KeAcquireInterruptSpinLock@4", "irql"),
    "KeAreApcsDisabled": ("_KeAreApcsDisabled@0", "boolean"),
    "KeDeregisterBugCheckCallback": ("_KeDeregisterBugCheckCallback@4", "boolean"),
    "KeQueryPriorityThread": ("_KeQueryPriorityThread@4", "long"),
    "KeQueryRuntimeThread": ("_KeQueryRuntimeThread@8", "ulong"),
    "KeRegisterBugCheckCallback": ("_KeRegisterBugCheckCallback@20", "boolean"),
    "KeReleaseInterruptSpinLock": ("_KeReleaseInterruptSpinLock@8", "void"),
    "MmAdvanceMdl": ("_MmAdvanceMdl@8", "status"),
    "MmAllocateMappingAddress": ("_MmAllocateMappingAddress@8", "pointer"),
    "MmAllocateNonCachedMemory": ("_MmAllocateNonCachedMemory@4", "pointer"),
    "MmFreeMappingAddress": ("_MmFreeMappingAddress@8", "void"),
    "MmFreeNonCachedMemory": ("_MmFreeNonCachedMemory@8", "void"),
    "MmIsNonPagedSystemAddressValid": ("_MmIsNonPagedSystemAddressValid@4", "boolean"),
    "MmMapLockedPagesWithReservedMapping": ("_MmMapLockedPagesWithReservedMapping@16", "pointer"),
    "MmProtectMdlSystemAddress": ("_MmProtectMdlSystemAddress@8", "status"),
    "MmUnmapReservedMapping": ("_MmUnmapReservedMapping@12", "void"),
    "ObGetObjectSecurity": ("_ObGetObjectSecurity@12", "status"),
    "ObReleaseObjectSecurity": ("_ObReleaseObjectSecurity@8", "void"),
    "PoRequestShutdownEvent": ("_PoRequestShutdownEvent@4", "status"),
    "PoSetSystemState": ("_PoSetSystemState@4", "void"),
    "PsGetVersion": ("_PsGetVersion@16", "boolean"),
    "RtlCheckRegistryKey": ("_RtlCheckRegistryKey@8", "status"),
    "RtlCompareString": ("_RtlCompareString@12", "long"),
    "RtlCreateRegistryKey": ("_RtlCreateRegistryKey@8", "status"),
    "RtlEqualString": ("_RtlEqualString@12", "boolean"),
    "RtlGetVersion": ("_RtlGetVersion@4", "status"),
    "RtlPrefixUnicodeString": ("_RtlPrefixUnicodeString@12", "boolean"),
    "RtlUpcaseUnicodeChar": ("_RtlUpcaseUnicodeChar@4", "wchar"),
    "RtlUpcaseUnicodeString": ("_RtlUpcaseUnicodeString@12", "status"),
    "RtlUpperChar": ("_RtlUpperChar@4", "char"),
    "RtlUpperString": ("_RtlUpperString@8", "void"),
    "RtlVerifyVersionInfo": ("_RtlVerifyVersionInfo@16", "status"),
    "ZwFlushKey": ("_ZwFlushKey@4", "status"),
    "ZwOpenSymbolicLinkObject": ("_ZwOpenSymbolicLinkObject@12", "status"),
    "ZwQuerySymbolicLinkObject": ("_ZwQuerySymbolicLinkObject@12", "status"),
    "ZwSetInformationFile": ("_ZwSetInformationFile@20", "status"),
}


def pe_refusals(exports, detectors, sets):
    """Use the VxD detector flags, including its per-family exceptions."""
    held = REFUSED_98 | wkw120list.REFUSED_600_98 | {name for _, name in XP98_HELD}
    flags = {row["name"]: row["flags"] for row in detectors if row["library"] == "WKW120.SYS"}
    refusals = {}
    for name in exports:
        if name in held:
            mask = 4  # both profiles, regardless of the option
        else:
            f = flags.get(name, 0)
            if f & wkw120list.W120_HELD:
                continue
            profiles = []
            for system in SYSTEMS[:3]:
                default, opted, _, _ = sets[system]
                option_only = (f & wkw120list.W120_OPTION or
                               (f & wkw120list.W120_FE_OPTION and system == "98 FE") or
                               (f & wkw120list.W120_REMOVE_LOCK and
                                name in opted and name not in default))
                profiles.append(bool(option_only))
            fe, se, me = profiles
            if se != me:
                raise GenError("%s: cannot use a common SE/Me refusal" % name)
            mask = int(fe) | (int(se) << 1)
        if mask:
            if name not in REFUSAL_ABI:
                raise GenError("%s: missing x86 refusal ABI" % name)
            decorated, result = REFUSAL_ABI[name]
            match = re.fullmatch("_" + re.escape(name) + r"@(0|[1-9][0-9]*)", decorated)
            if not match or int(match[1]) % 4:
                raise GenError("%s: expected x86 stdcall decoration, got %s" % (name, decorated))
            refusals[name] = (mask, int(match[1]), result)
    return refusals


def refusal_test_rows(refusals):
    lines = []
    for name, (mask, stack_bytes, result) in refusals.items():
        value = "STATUS_NOT_SUPPORTED" if result == "status" else "0"
        lines.append('    { "%s", %d, %d, %s, %d, PE_ON_98 },' %
                     (name, mask, stack_bytes, value, result != "void"))
    return "\n".join(lines) + "\n"


# The trees whose names are served by a form of wkw120.c (design record 0041,
# section 4) or by a portable file's own non-static symbol (remove_lock.c).
FORM_TREES = frozenset(("kernel/wkw120.c", "kernel/remove_lock.c", "kernel/irp.c",
                        "kernel/devqueue.c", "kernel/wdmpages.h", "kernel/wdmcpu.c",
                        "kernel/controller.c", "kernel/halbeep.c", "kernel/wkw120mem.c"))
TABLE_TREES = frozenset(("kernel/wdmrtl.c", "kernel/wdmsvc.c", "kernel/bitmap.c", "kernel/wdmrange.c",
                         "kernel/csq.c", "kernel/wdmsd.c"))


class GenError(Exception):
    pass


def over_pair(token):
    """An Over name as (module, name): hal:Name under hal.dll, else ntoskrnl.exe."""
    if token.startswith("hal:"):
        return ("hal.dll", token[4:])
    return ("ntoskrnl.exe", token)


def read_native(path):
    with open(path, newline="", encoding="ascii") as f:
        rows = list(csv.DictReader(f))
    for r in rows:
        if None in r or None in r.values():
            raise GenError("native: %s %s has not one field per column" % (r["Module"], r["Name"]))
        r.setdefault("Approx", "-")
        if r["Approx"] not in ("-", APPROX_FILE):
            raise GenError("native: %s has Approx %r" % (r["Name"], r["Approx"]))
    return rows


def xp98_rows():
    """The supplement's extra names, including detector-only slots."""
    rows = []
    for module, name, native_on, over in XP98_FORMS + xp98_wrappers() + XP98_FORM_TAIL + XP98_LATE_FORMS:
        # These forms are outside the Windows 2000 adoption inventory.
        tree = "kernel/wdmrange.c" if name in XP98_RANGES else "kernel/wkw120.c"
        row = {"Module": module.upper(), "Name": name, "Over": over,
               "Tree": tree, "Approx": "-", "State 2000": "-"}
        for system, state in zip(SYSTEMS[:3], STATES[:3]):
            row[state] = "-" if system in native_on else ("none" if name in REFUSED_98 else "partial")
        rows.append(row)
    return rows


def read_common(path):
    rows = []
    with open(path, newline="", encoding="ascii") as f:
        for line in f:
            line = line.rstrip("\r\n")
            if not line:
                raise GenError("common: a blank line")
            parts = line.split()
            if len(parts) != 2:
                raise GenError("common: line %r" % line)
            rows.append((parts[0], parts[1]))
    return rows


def kind_of(name, tree):
    """1 for a form of wkw120.c, 0 for a portable export-table lookup, 2 for
    a name with no form of this step, served by its approximation alone (a
    name with no tree)."""
    if tree == "-":
        return 2
    if tree == "kernel/wdmrtl.c":
        if name in ("InterlockedPopEntrySList", "InterlockedPushEntrySList"):
            return 1
        return 0
    if tree in TABLE_TREES:
        return 0
    if tree in FORM_TREES:
        return 1
    raise GenError("native: %s has tree %r" % (name, tree))


def approximated(r):
    return r.get("Approx", "-") == APPROX_FILE


def exports(rows):
    """The exported names of native.csv, ascending: every row exact or
    partial on some family, or approximated, under ntoskrnl.exe or
    hal.dll."""
    names = []
    for r in rows:
        if r["Module"].lower() not in MODULES:
            continue
        if r["Name"] in REFUSED_98 and r["State 2000"] == "-":
            continue
        if not (any(r[s] in SUPPLIED for s in STATES) or approximated(r)):
            continue
        names.append(r["Name"])
    return sorted(names)


def approx_bits(r):
    """Bit 1: the approximation serves the 98 family (recorded none there
    and supplied on none of the three); bit 2: an option name on 2000."""
    bits = 0
    if approximated(r):
        if any(r[s] == "none" for s in STATES[:3]) and not any(r[s] in SUPPLIED for s in STATES[:3]):
            bits |= 1
        if r["State 2000"] == "none":
            bits |= 2
    return bits


def in2000(name, r):
    """Forms for the 2000 supplement table: 1 default, 2 opt-in."""
    if name == "ExfInterlockedCompareExchange64":
        return 0
    return {"exact": 1, "partial": 2}.get(r["State 2000"], 0)


def binding_sets(rows, names, detectors=()):
    """The binding sets of design record 0042, section 4.6, per system:
    {system: (default, opted, scoped, complete)}, each set {name: implementation},
    checked against the exported names."""
    exported = set(names)
    xp_extras = {row["name"] for row in detectors
                 if row["library"] == "WKW120.SYS" and row["flags"] & wkw120list.W120_XP_EXTRA}
    out = {}
    for system, state in zip(SYSTEMS, STATES):
        override_locks = system != "2000" and any(
            r["Name"] == wkw120list.REMOVE_LOCK_WAIT and r[system] == "absent" for r in rows)
        legacy_lock = system != "2000" and any(
            r["Name"] == "IoAcquireRemoveLockEx" and r[system] == "absent" for r in rows)
        default, opted, scoped = {}, {}, {}
        complete = True
        # The adopted stub resolves this XP-extra name through a CPU
        # check. An unconditional entry here would bypass that check.
        candidates = [r for r in rows
                      if not (system == "2000" and r["Name"] in XP_DEBUG | {"ExfInterlockedCompareExchange64"})]
        for r in candidates:
            if r["Module"].lower() not in MODULES:
                continue
            name, s = r["Name"], r[state]
            if system != "2000" and name in XP98_SCOPED and not (
                    system == "98 FE" and name in XP98_FE_PUBLISHED):
                scoped[name] = r["Tree"]
                if s != "-" and name not in xp_extras:
                    complete = False   # scope cannot complete the system-wide set
                continue
            if r["Module"] == "NTOSKRNL.EXE" and name in wkw120list.REMOVE_LOCK and override_locks:
                opted[name] = r["Tree"]
                if s in SUPPLIED and (name != wkw120list.REMOVE_LOCK_WAIT or legacy_lock):
                    default[name] = r["Tree"]
                continue
            if s == "-":
                continue                    # present on the system: its own
            held = system != "2000" and name in HELD98
            if held and name in REFUSED_98:
                # A refusal of record 0109: refused at load, outside the
                # completeness gate (maintainers: "Level, skip refused").
                continue
            if s in SUPPLIED and not held and not (system == "2000" and in2000(name, r) != 1):
                provider = r["Tree"]
                if system == "2000" and name == "RtlHashUnicodeString":
                    provider = "kernel/wkw120.c"
                if system == "2000" or not wkw120list.conditional_flags(name) & wkw120list.W120_OPTION:
                    default[name] = provider
                opted[name] = provider
            elif system == "2000" and s == "partial":
                opted[name] = r["Tree"]
            elif s == "none" and approximated(r) and not held:
                opted[name] = APPROX_FILE
            elif system == "2000" or name not in xp_extras:
                complete = False            # absent and not bound: held, or not yet supplied
        if system != "2000":
            for name in FORMAT_REPLACEMENTS:
                if name in exported:
                    impl = "kernel/wkw120.c" if name in (SNPRINTF, "DbgPrint") else "kernel/wdmrtl.c"
                    default[name] = opted[name] = impl
        for name in list(default) + list(opted) + list(scoped):
            if name not in exported:
                raise GenError("%s: %s is in a binding set but not exported" % (system, name))
        for name, impl in default.items():
            if opted.get(name) != impl:
                raise GenError("%s: the option changes the default binding of %s" % (system, name))
        if system != "2000":
            for name in HELD98:
                if name in opted:
                    raise GenError("%s: the held name %s is bound" % (system, name))
        if complete:
            for r in candidates:
                if (r["Module"].lower() in MODULES and r[state] != "-" and r["Name"] not in opted and
                        not (system != "2000" and
                             (r["Name"] in xp_extras or r["Name"] in (HELD98 & REFUSED_98)))):
                    raise GenError("%s: marked complete with %s absent" % (system, r["Name"]))
        out[system] = (default, opted, scoped, complete)
    return out


def exported_rows(rows):
    by_name = {}
    for r in rows:
        by_name.setdefault(r["Name"], r)
    out = []
    for name in exports(rows):
        r = by_name[name]
        if r["Module"].lower() not in MODULES:
            raise GenError("%s: module %r" % (name, r["Module"]))
        out.append((name, r))
    return out


# The last name the released Windows 2000 loader stubs import from WKW120.SYS,
# and its place in that image's export names, which each stub records beside
# the name. An export that sorts before it changes the stubs' bytes, and
# Setup then takes them for new ones: over a WDM 1.20 supplement with an
# adopted driver it refuses to update.
STUB_LAST_IMPORT = ("WmiTraceMessageVa", 396)


def stub_hint_problem(exports):
    """None while EXPORTS, a .def's export names, leave the stubs' place."""
    name, place = STUB_LAST_IMPORT
    names = sorted(exports)
    if name not in names:
        return "%s is not exported" % name
    if names.index(name) != place:
        return ("%s is export %d, %d in the released kits: a new export has to "
                "sort after it" % (name, names.index(name), place))
    return None


def def_exports(path):
    with open(path, encoding="ascii") as f:
        return [line.split()[0].split("=")[0] for line in f.read().splitlines()[1:] if line.strip()]


def write_file(path, text):
    with open(path, "w", newline="", encoding="ascii") as f:
        f.write(text)


# The XP-only forms are resolved by the 98 detectors and are outside the
# original WDM 1.20 audit and completeness sets.
XP_VERSION_9X = ("RtlGetVersion", "RtlVerifyVersionInfo")
XP_BUS_9X = ("HalGetBusDataByOffset", "IoQueryDeviceDescription")
XP_MEMORY_9X = ("MmAllocateNonCachedMemory", "MmFreeNonCachedMemory", "MmIsNonPagedSystemAddressValid",
                "MmAllocateContiguousMemorySpecifyCache", "MmFreeContiguousMemorySpecifyCache")


def gen(rows, common, out, tier=None, *, xp_version=True, detectors=(), route_threads=False,
        thread_candidate=False):
    common = [pair for pair in common if pair not in BOOT_EXCLUDED]
    common_set = set(common)
    if tuple(THREAD_ABI) != wkw120list.THREAD_GROUP:
        raise GenError("thread aliases do not match the ordered override group")
    if route_threads or any(row["flags"] & wkw120list.W120_THREAD_GROUP for row in detectors):
        missing = THREAD_BOOT - {name for module, name in common if module == "ntoskrnl.exe"}
        if missing:
            raise GenError("thread originals missing from the boot IAT: " + ", ".join(sorted(missing)))
        missing = THREAD_BOOT_HAL - {name for module, name in common if module == "hal.dll"}
        if missing:
            raise GenError("thread originals missing from the HAL boot IAT: " + ", ".join(sorted(missing)))
    # The names this step supplies: exact, partial or approximated on some
    # family, under ntoskrnl.exe or hal.dll, then the level name, then the
    # override names native.csv does not carry, for the 2000 stub.
    pairs = exported_rows(rows)
    extra = sorted(OVERRIDE_EXTRA)
    xp_names = list(XP_VERSION_9X + XP_BUS_9X + XP_MEMORY_9X) if xp_version else []
    names = [name for name, r in pairs] + [LEVEL] + list(FORMAT_REPLACEMENTS) + extra + xp_names
    kinds = ([kind_of(name, r["Tree"]) for name, r in pairs] + [1] +
             [int(n in (SNPRINTF, "DbgPrint")) for n in FORMAT_REPLACEMENTS] + [1] * (len(extra) + len(xp_names)))
    for name, r in pairs:
        if kind_of(name, r["Tree"]) == 2 and not approx_bits(r):
            raise GenError("%s: no form and no approximation serving it" % name)
    sets = binding_sets(rows, [n for n in names if n not in OVERRIDE_EXTRA], detectors)
    tier = tier or {}
    # A 6.00 name refused on the 98 family is not exported, as the refusals
    # of record 0109 are not: a direct importer of WKW120.SYS is refused too.
    added = sorted(set(tier) - set(names) - wkw120list.REFUSED_600_98 - DATA_EXPORTS.keys())
    if set(tier) & set(extra):
        raise GenError("the 6.00 tier overlaps a Windows 2000 override")
    names += added
    kinds += [3] * len(added)
    sources = [r for _, r in pairs] + [None] * (1 + len(FORMAT_REPLACEMENTS) + len(extra) + len(xp_names) + len(added))
    if len(names) != len(kinds) or len(names) != len(sources) or len(set(names)) != len(names):
        raise GenError("inconsistent WKW120 export slots")
    slots = list(zip(names, kinds, sources))
    refusals = pe_refusals(names, detectors, sets)
    for name, r in pairs:
        for t in r["Over"].split():
            if t == "-":
                continue
            if over_pair(t) not in common_set:
                raise GenError("%s: Over name %s is not in the boot import set" % (name, t))

    # The thunks: one per name, the same ascending order the .def and the
    # table use, so that i names the slot of _W120Target.
    lines = ["; WKW120.SYS's export thunks, generated from native.csv by",
             "; src/installer/mkw120sys.py (design record 0041, section 10). Each",
             "; thunk jumps to its slot or directly to a guarded platform form.",
             "; A jump preserves the calling convention.", "",
             "        bits    32", "        section .text", "",
             "%ifdef WKW120_ELF_TEST",
             "    %define TARGETS W120Target",
             "    %define LOG_REFUSAL WkW120LogRefusal",
             "%else",
             "    %define TARGETS _W120Target",
             "    %define LOG_REFUSAL _WkW120LogRefusal",
             "%endif", "        extern TARGETS", ""]
    if PLATFORM != PLATFORM_THUNK_BYTES.keys():
        raise GenError("platform thunks must all have a guarded x86 entry")
    for i, name in enumerate(names):
        direct = None
        if name in PLATFORM_THUNK_BYTES:
            direct = "W120_GUARDED_" + name
            lines.extend([
                "%ifdef WKW120_ELF_TEST",
                "    %%define %s W120_%s" % (direct, name),
                "%else",
                "    %%define %s _W120_%s@%d" % (direct, name, PLATFORM_THUNK_BYTES[name]),
                "%endif",
                "        extern  " + direct,
            ])
        lines.append("        global  _W120X_%s" % name)
        lines.append("_W120X_%s:" % name)
        if direct:
            lines.append("        jmp     " + direct)
        else:
            lines.append("        jmp     dword [TARGETS + 4*%d]" % i)
        lines.append("")
    if refusals:
        lines.extend(["        extern LOG_REFUSAL", ""])
    for name, (_, stack_bytes, result) in refusals.items():
        lines.extend([
            "%ifdef WKW120_ELF_TEST",
            "    %define REFUSE W120R_" + name,
            "%else",
            "    %define REFUSE _W120R_" + name,
            "%endif",
            "        global REFUSE", "REFUSE:",
            "        push    ebp",
            "        mov     ebp, esp",
            "        and     esp, -16",
            "        sub     esp, 12",
            "        push    dword .name",
            "        call    LOG_REFUSAL",
            "        mov     esp, ebp",
            "        pop     ebp",
        ])
        if result == "status":
            lines.append("        mov     eax, 0xc00000bb  ; STATUS_NOT_SUPPORTED")
        elif result != "void":
            lines.append("        xor     eax, eax")
        lines.extend(["        ret     %d" % stack_bytes if stack_bytes else "        ret",
                      '    .name: db "%s", 0' % name, "        %undef REFUSE", ""])
    lines.extend(["%ifdef WKW120_ELF_TEST", "        section .rodata",
                  "        global WkW120HostThunks", "WkW120HostThunks:"])
    lines.extend("        dd _W120X_" + name for name in names)
    lines.extend(["        section .note.GNU-stack noalloc noexec nowrite progbits", "%endif"])
    write_file(os.path.join(out, "wkw120x.asm"), "\n".join(lines) + "\n")

    # The export directory: the thunks first, then the private exports. link
    # adds the underscore to the plain thunk name and reads the decorated
    # private name as it stands. No ordinals: the 2000 stub's import library
    # then binds by name, so a changed export set never moves its binding.
    lines = ["EXPORTS"]
    for name in names:
        lines.append("    %s=W120X_%s" % (name, name))
    for name, (symbol, _, _, _) in DATA_EXPORTS.items():
        lines.append("    %s=%s DATA" % (name, symbol))
    for name, bytes_args in PRIVATE:
        lines.append("    %s=_%s@%d" % (name, name, bytes_args))
    for name, target in THREAD_PRIVATE.items():
        lines.append("    %s=%s PRIVATE" % (name, target))
    if thread_candidate or route_threads:
        for name, target in CANDIDATE_THREAD_PRIVATE.items():
            lines.append("    %s=%s PRIVATE" % (name, target))
    if route_threads:
        for name, target in ROUTE_THREAD_PRIVATE.items():
            lines.append("    %s=%s PRIVATE" % (name, target))
    write_file(os.path.join(out, "wkw120.def"), "\n".join(lines) + "\n")

    # The table WkW120Initialize fills _W120Target from; In2000 marks the names
    # the supplement answers on 2000 by default, read by
    # W120_MmGetSystemRoutineAddress on its 2000 path, and Approx the names
    # wkw120opt.c's approximations serve (design record 0042, section 4.3).
    lines = ["/* WKW120.SYS's export table, generated from native.csv by",
             " * src/installer/mkw120sys.py (design record 0041, section 10). Form 1",
             " * is a form of wkw120.c, Form 0 a name looked up in the portable",
             " * export tables by WkW120Initialize, Form 2 a name with no form but",
             " * its approximation; In2000 is 1 for a default form, 2 for an opt-in",
             " * form; Approx bit 1 marks an approximation serving the 98 family,",
             " * bit 2 one serving 2000 (design record 0042, section 4.3); Override",
             " * marks the scoped 2000 overrides (design record 0041, section 4.4).", " */",
             "#include <ntddk.h>", "",
             "typedef struct { const char *Name; ULONG Form; ULONG In2000; ULONG Approx; ULONG Override; } WK_W120_TABENT;", "",
             "PVOID W120Target[%d];" % len(names), "",
             "WK_W120_TABENT WkW120Table[] = {"]
    for name, kind, r in slots:
        if name == LEVEL:
            lines.append("    { \"%s\", %d, 0, 0, 1 }," % (name, kind))
        elif kind == 3 or name in xp_names or name in FORMAT_REPLACEMENTS:
            lines.append('    { "%s", %d, 0, 0, 0 },' % (name, kind))
        elif r is None:
            lines.append("    { \"%s\", %d, 1, 0, 1 }," % (name, kind))
        else:
            lines.append('    { "%s", %d, %d, %d, %d },' % (name, kind, in2000(name, r), approx_bits(r),
                                                           int(name in SECTION44 or name in OVERRIDE_WITH_98_FORM)))
    lines.append("};")
    lines.append("#define W120_ARRAY_COUNT(a) (sizeof(a) / sizeof((a)[0]))")
    lines.append("const ULONG WkW120Count = W120_ARRAY_COUNT(WkW120Table);")
    lines.append("/* The 2000 opted-in set complete (design record 0042, section 4.6). */")
    lines.append("ULONG WkW120Complete2000 = %d;" % (1 if sets["2000"][3] else 0))
    # The refusals of record 0109: on the 98 family MmGetSystemRoutineAddress
    # answers these from the system alone, NULL where it has none.
    refused98 = sorted(REFUSED_98 | wkw120list.REFUSED_600_98 | {name for _, name in XP98_HELD})
    lines.append("/* The 98-family refusals (design record 0109). */")
    lines.append("const char *const WkW120Refused98[] = {")
    lines.extend('    "%s",' % name for name in refused98)
    lines.append("    0")
    lines.append("};")
    lines.append("")
    lines.append("#if !defined(WKW120_TEST_HOOKS) || defined(WKW120_ELF_TEST)")
    lines.append("/* Assembler labels: take their addresses, never call from C. */")
    lines.extend("extern const char W120R_%s[];" % name for name in refusals)
    lines.extend(["typedef struct { ULONG Mask; PVOID Address; } WK_W120_PE_REFUSAL;",
                  "const WK_W120_PE_REFUSAL WkW120PeRefusal[] = {"])
    lines.extend("    { %d, (PVOID)W120R_%s }," % (refusals[name][0], name)
                 if name in refusals else "    { 0, 0 }," for name, _, _ in slots)
    lines.append("};")
    lines.extend(["typedef char WK_W120_REFUSAL_COUNT_MATCHES[",
                  "    W120_ARRAY_COUNT(WkW120PeRefusal) == W120_ARRAY_COUNT(WkW120Table) ? 1 : -1];",
                  "const ULONG WkW120PeRefusalCount = W120_ARRAY_COUNT(WkW120PeRefusal);"])
    lines.append("#endif")
    write_file(os.path.join(out, "wkw120refusal-test.h"), refusal_test_rows(refusals))
    write_file(os.path.join(out, "wkw120tab.c"), "\n".join(lines) + "\n")

    # The binding sets, for the reader of the build.
    lines = []
    for system in SYSTEMS:
        default, opted, scoped, complete = sets[system]
        lines.append("[%s] complete=%d" % (system, 1 if complete else 0))
        for name in sorted(opted):
            lines.append("%s %s %s" % ("default" if name in default else "option", name, opted[name]))
        for name in sorted(scoped):
            lines.append("scoped %s %s" % (name, scoped[name]))
    if tier:
        tier_flags = {row["name"]: row["flags"] for row in detectors
                      if row["library"] == "WKW120.SYS" and row["flags"] & wkw120list.W120_600}
        for index, system in enumerate(SYSTEMS[:3]):
            default, opted, scoped, complete = sets[system]
            extended = dict(opted)
            for name, states in tier.items():
                if states[index] != "absent":
                    continue
                flags = tier_flags.get(name, 0)
                if flags & (wkw120list.W120_REFUSED | wkw120list.W120_XP_EXTRA):
                    continue
                if flags & (wkw120list.W120_HELD | wkw120list.W120_SCOPED):
                    complete = False
                elif name in names:
                    extended[name] = "kernel/wdm600.c"
                elif flags:
                    complete = False
            # Static sets assume qualified providers. At runtime the VxD
            # also checks the shared work-item family and regards a known
            # unavailable CONFIGMG eject service as inapplicable.
            lines.append("[%s WDM 6.00] complete=%d" % (system, complete))
            for name in sorted(extended):
                label = "option600" if name in tier_flags else "default" if name in default else "option"
                lines.append("%s %s %s" % (label, name, extended[name]))
    write_file(os.path.join(out, "wkw120-sets.txt"), "".join(line + "\r\n" for line in lines))

    # The plain export list the VxD's list generator checks against, named so
    # that LINK's own WKW120.exp (the -implib export object) never overwrites
    # it on a case-insensitive build host.
    write_file(os.path.join(out, "wkw120-exports.txt"), "".join(n + "\r\n" for n in names + list(DATA_EXPORTS)))

    # The import table over the boot set.
    lines = ["; WKW120.SYS's boot import set, selected from wkw120.common by",
             "; src/installer/mkw120sys.py (design record 0039, section 3.4): one",
             "; import slot per pair, so that every boot import is in the image and",
             "; the 98-family lookup reads each bound address from its slot.", "",
             "        bits    32", "        section .rdata", ""]
    for module, name in common:
        lines.append("        extern  __imp__%s" % name)
    lines.append("")
    lines.append("WkW120ImpNames:")
    for i, (module, name) in enumerate(common):
        lines.append("WkW120ImpName%d:      db      '%s', 0" % (i, name))
    lines.append("")
    lines.append("        section .data")
    lines.append("        global  _WkW120Imports")
    lines.append("_WkW120Imports:")
    for i, (module, name) in enumerate(common):
        lines.append("        dd      WkW120ImpName%d" % i)
        lines.append("        dd      %d" % (0 if module == "ntoskrnl.exe" else 1))
        lines.append("        dd      __imp__%s" % name)
    lines.append("        dd      0")
    write_file(os.path.join(out, "wkw120imp.asm"), "\n".join(lines) + "\n")

    # The import-library .def files.
    by_module = {}
    for module, name in common:
        by_module.setdefault(module, []).append(name)
    for module in MODULES:
        lines = ["LIBRARY %s" % module, "EXPORTS"]
        lines.extend("    " + name + (" DATA" if name in BOOT_DATA[module] else "")
                     for name in by_module[module])
        stem = "ntoskrnl" if module == "ntoskrnl.exe" else "hal"
        write_file(os.path.join(out, stem + ".def"), "\n".join(lines) + "\n")

    return len(names) + len(DATA_EXPORTS), len(common)


# ---------------------------------------------------------------------------
# The linked image's export directory
# ---------------------------------------------------------------------------

def image_layout(data):
    if data[:2] != b"MZ":
        raise GenError("image: no MZ header")
    pe = struct.unpack_from("<I", data, 0x3C)[0]
    if data[pe:pe + 4] != b"PE\0\0":
        raise GenError("image: no PE signature")
    sections = struct.unpack_from("<H", data, pe + 6)[0]
    optional = struct.unpack_from("<H", data, pe + 20)[0]
    opt = pe + 24
    if struct.unpack_from("<H", data, opt)[0] != 0x10B:
        raise GenError("image: not PE32")
    table = opt + optional
    spans = [struct.unpack_from("<III", data, table + 40 * k + 12)
             for k in range(sections)]

    def section_offset(rva, size):
        for va, rawsize, raw in spans:
            relative = rva - va
            if 0 <= relative and relative + size <= rawsize and raw + relative + size <= len(data):
                return raw + relative, min(raw + rawsize, len(data))
        raise GenError("image: RVA %#x outside section data" % rva)

    def offset(rva, size=1):
        return section_offset(rva, size)[0]

    def import_name(rva, prefix=0):
        start, end = section_offset(rva, prefix + 1)
        start += prefix
        stop = data.find(b"\0", start, end)
        if stop < 0:
            raise GenError("image: unterminated import name at RVA %#x" % rva)
        return data[start:stop].decode("ascii")

    return opt, optional, offset, import_name


def image_exports(data):
    """The names of the export directory of a PE32 image."""
    def u32(o):
        return struct.unpack_from("<I", data, o)[0]

    try:
        opt, optional, offset, _ = image_layout(data)
        if optional < 104:
            raise GenError("image: no export directory entry")
        export_rva = u32(opt + 96)
        if not export_rva:
            return []
        d = offset(export_rva, 40)
        count = u32(d + 24)
        names = offset(u32(d + 32), count * 4)
        out = []
        for k in range(count):
            at = offset(u32(names + 4 * k))
            end = data.index(b"\0", at)
            out.append(data[at:end].decode("ascii"))
        return out
    except (struct.error, ValueError) as e:
        raise GenError("image: malformed (%s)" % e)


def check_data_export(data, name=DATA_EXPORT):
    """Require a resident data cell of the expected width and initial value."""
    _, width, initial, writable = DATA_EXPORTS[name]
    opt, optional, offset, _ = image_layout(data)
    export_rva, export_size = struct.unpack_from("<II", data, opt + 96)
    exp = offset(export_rva, 40)
    functions, count, addresses, names, ordinals = struct.unpack_from("<5I", data, exp + 20)
    table = offset(names, 4 * count)
    ordinal_table = offset(ordinals, 2 * count)
    for index in range(count):
        at = offset(struct.unpack_from("<I", data, table + 4 * index)[0])
        if data[at:data.index(b"\0", at)] == name.encode("ascii"):
            ordinal = struct.unpack_from("<H", data, ordinal_table + 2 * index)[0]
            break
    else:
        raise GenError("image: missing " + name)
    if ordinal >= functions:
        raise GenError("image: invalid data export ordinal")
    rva = struct.unpack_from("<I", data, offset(addresses + 4 * ordinal, 4))[0]
    if export_rva <= rva < export_rva + export_size:
        raise GenError("image: forwarded data export")
    sections = struct.unpack_from("<H", data, opt - 18)[0]
    for index in range(sections):
        at = opt + optional + 40 * index
        size, va, raw_size = struct.unpack_from("<III", data, at + 8)
        if va <= rva and rva + width <= va + (size or raw_size):
            flags = struct.unpack_from("<I", data, at + 36)[0]
            if (rva % width or flags & 0x22000000 or not flags & 0x40000000 or
                    bool(flags & 0x80000000) != writable):
                raise GenError("image: invalid contents or section for " + name)
            raw = min(width, max(0, va + raw_size - rva))
            at = offset(rva, raw) if raw else 0
            if int.from_bytes(data[at:at + raw], "little") != initial:
                raise GenError("image: invalid contents or section for " + name)
            return
    raise GenError("image: data export outside the image")


def check_boot_imports(data, required=(), required_hal=()):
    """Check the boot IAT layout and each module's required named imports."""
    try:
        opt, optional, offset, import_name = image_layout(data)
        if optional < 200:
            raise GenError("image: no IAT directory entry")
        imports, size = struct.unpack_from("<II", data, opt + 104)
        iat, iat_size = struct.unpack_from("<II", data, opt + 192)
        if not imports or size < 40 or size % 20 or not iat or not iat_size or iat_size % 4:
            raise GenError("image: invalid import or IAT directory")
        offset(iat, iat_size)
        first = offset(imports, size)
        modules, ranges = [], []
        required_by_module = {"ntoskrnl.exe": set(required), "hal.dll": set(required_hal)}
        named_imports = {module: set() for module, names in required_by_module.items() if names}
        for pos in range(first, first + size - 20, 20):
            lookup, timestamp, chain, name, thunk = struct.unpack_from("<IIIII", data, pos)
            if not lookup or timestamp or chain or not name or not iat <= thunk < iat + iat_size:
                raise GenError("image: invalid boot import descriptor")
            module = import_name(name).lower()
            modules.append(module)
            end = thunk
            while end < iat + iat_size:
                value = struct.unpack_from("<I", data, offset(end, 4))[0]
                expected = struct.unpack_from("<I", data, offset(lookup + end - thunk, 4))[0]
                if value != expected:
                    raise GenError("image: IAT and lookup differ at %#x" % end)
                end += 4
                if not value:
                    break
                if module in named_imports and not value & 0x80000000:
                    named_imports[module].add(import_name(value, 2))  # IMAGE_IMPORT_BY_NAME hint
            else:
                raise GenError("image: unterminated IAT for %s" % module)
            ranges.append((thunk, end))
        if any(data[first + size - 20:first + size]):
            raise GenError("image: missing import descriptor terminator")
        next_slot = iat
        for start, end in sorted(ranges):
            if start != next_slot:
                raise GenError("image: IAT gap or overlap at %#x" % next_slot)
            next_slot = end
        if next_slot != iat + iat_size:
            raise GenError("image: uncovered IAT slots at %#x" % next_slot)
        if len(modules) != len(set(modules)):
            raise GenError("image: duplicate boot import module")
        for module, names in required_by_module.items():
            missing = names - named_imports.get(module, set())
            if missing:
                raise GenError("image: missing %s boot IAT names: %s" % (module, ", ".join(sorted(missing))))
    except (struct.error, ValueError) as e:
        raise GenError("image: malformed (%s)" % e)


def check_image(data, listed, route_threads=False, thread_candidate=False):
    """None when the image exports exactly the listed names and the private
    exports, else what differs."""
    want = set(listed) | {name for name, _ in PRIVATE} | THREAD_PRIVATE.keys()
    if thread_candidate or route_threads:
        want.update(CANDIDATE_THREAD_PRIVATE)
    if route_threads:
        want.update(ROUTE_THREAD_PRIVATE)
    got = image_exports(data)
    if len(got) != len(set(got)):
        return "a name exported twice"
    missing, extra = sorted(want - set(got)), sorted(set(got) - want)
    if missing or extra:
        return "missing %s, not listed %s" % (", ".join(missing) or "none", ", ".join(extra) or "none")
    return None


def synthetic_image(names):
    """A PE32 image of one section holding an export directory of NAMES, for
    the self-test."""
    va, raw = 0x1000, 0x200
    strings = b""
    rvas = []
    base = 40 + 4 * len(names)
    for n in names:
        rvas.append(va + base + len(strings))
        strings += n.encode("ascii") + b"\0"
    section = bytearray(40) + b"".join(struct.pack("<I", r) for r in rvas) + strings
    struct.pack_into("<I", section, 24, len(names))
    struct.pack_into("<I", section, 32, va + 40)
    size = (len(section) + 0x1FF) & ~0x1FF
    section += bytes(size - len(section))
    head = bytearray(raw)
    head[0:2] = b"MZ"
    struct.pack_into("<I", head, 0x3C, 0x40)
    head[0x40:0x44] = b"PE\0\0"
    struct.pack_into("<HH", head, 0x44, 0x14C, 1)
    struct.pack_into("<H", head, 0x54, 224)
    struct.pack_into("<H", head, 0x58, 0x10B)
    struct.pack_into("<I", head, 0x58 + 96, va)
    e = 0x58 + 224
    struct.pack_into("<IIII", head, e + 8, size, va, size, raw)
    return bytes(head) + bytes(section)


def synthetic_data_export(name=DATA_EXPORT):
    """A PE32 export of a data cell, with a separate code section."""
    _, width, initial, writable = DATA_EXPORTS[name]
    data = bytearray(synthetic_image([name]))
    opt, raw, va = 0x58, 0x200, 0x1000
    struct.pack_into("<H", data, 0x46, 2)
    struct.pack_into("<I", data, opt + 100, 0x80)
    struct.pack_into("<I", data, opt + 224 + 36, 0xC0000040 if writable else 0x40000040)
    struct.pack_into("<II", data, raw + 20, 1, 1)
    struct.pack_into("<I", data, raw + 28, va + 0x80)
    struct.pack_into("<I", data, raw + 36, va + 0x84)
    struct.pack_into("<I", data, raw + 0x80, va + 0x88)
    data[raw + 0x88:raw + 0x88 + width] = initial.to_bytes(width, "little")
    code_section = opt + 224 + 40
    struct.pack_into("<IIII", data, code_section + 8, 0x200, 0x2000, 0x200, len(data))
    struct.pack_into("<I", data, code_section + 36, 0x60000020)
    data.extend(struct.pack("<I", 0x7fffffff) + bytes(0x1fc))
    return data


def synthetic_imports():
    """An unbound PE32 image with two descriptors and two IAT ranges."""
    data = bytearray(synthetic_image(["A"]))
    opt, raw, va = 0x58, 0x200, 0x1000
    struct.pack_into("<II", data, opt + 104, va + 0x80, 60)
    struct.pack_into("<II", data, opt + 192, va + 0xD0, 16)
    struct.pack_into("<IIIII", data, raw + 0x80, va + 0xC0, 0, 0, va + 0xE0, va + 0xD0)
    struct.pack_into("<IIIII", data, raw + 0x94, va + 0xC8, 0, 0, va + 0xF0, va + 0xD8)
    for start in (0xC0, 0xD0):
        struct.pack_into("<IIII", data, raw + start, va + 0x110, 0, va + 0x118, 0)
    data[raw + 0xE0:raw + 0xEC] = b"ntoskrnl.exe"
    data[raw + 0xF0:raw + 0xF7] = b"hal.dll"
    data[raw + 0x112:raw + 0x114] = b"X\0"
    data[raw + 0x11A:raw + 0x11C] = b"Y\0"
    return data


# ---------------------------------------------------------------------------
# Self-test
# ---------------------------------------------------------------------------

def override_out_of_98(rows):
    """None of the section 4.4 names may be supplied on the 98 family by a
    form (record 0042, section 4.3): each row it has records none there."""
    by_name = {}
    for r in rows:
        by_name.setdefault(r["Name"], r)
    for name in SECTION44 | OVERRIDE_EXTRA:
        r = by_name.get(name)
        if r is None:
            continue
        for st in STATES[:3]:
            if r[st] in SUPPLIED:
                return False
    return True


def selftest():
    # Force an XP fastcall export into the refusal set and verify rejection.
    from unittest.mock import patch
    fastcall = "KeAcquireSpinLockRaiseToSynch"
    with patch.dict(globals(), REFUSED_98=frozenset({fastcall})):
        with patch.dict(REFUSAL_ABI, {fastcall: ("@KeAcquireSpinLockRaiseToSynch@4", "irql")}):
            try:
                pe_refusals([fastcall], (), {})
            except GenError as failure:
                if "expected x86 stdcall decoration" not in str(failure):
                    return "fastcall refusal failed for the wrong reason"
            else:
                return "generated a stdcall refusal for an XP fastcall export"
    import tempfile
    head = ("Module,Name,98 FE,98 SE,ME,2000 RTM,2000 SP1,2000 SP3,2000 SP4,Kind,Over,Tree,"
            "State 98 FE,State 98 SE,State ME,State 2000,Why,Approx\r\n")

    def native_of(t, body):
        path = os.path.join(t, "native.csv")
        with open(path, "w", newline="") as f:
            f.write(head + body)
        return read_native(path)

    with tempfile.TemporaryDirectory() as t:
        good = ("NTOSKRNL.EXE,IoForm,absent,present,present,present,present,present,present,portable,KeX,kernel/wkw120.c,exact,-,-,-,a,-\r\n"
                "NTOSKRNL.EXE,IoTable,absent,present,present,present,present,present,present,portable,KeX,kernel/wdmrtl.c,exact,-,-,-,b,-\r\n"
                "HAL.DLL,HalForm,absent,present,present,present,present,present,present,portable,hal:KfX,kernel/wkw120.c,exact,-,-,-,c,-\r\n"
                "NTOSKRNL.EXE,IoLock,absent,present,present,present,present,present,present,portable,KeX,kernel/remove_lock.c,exact,-,-,-,d,-\r\n"
                "NTOSKRNL.EXE,IoApprox,absent,absent,absent,absent,absent,absent,absent,system-object,-,-,none,none,none,none,g,kernel/wkw120opt.c\r\n"
                "NTOSKRNL.EXE,MmVerify,absent,absent,absent,absent,absent,absent,absent,system-object,-,kernel/wdmsvc.c,exact,exact,exact,none,h,kernel/wkw120opt.c\r\n")
        common = os.path.join(t, "common.txt")
        with open(common, "w", newline="") as f:
            f.write("ntoskrnl.exe KeX\r\nhal.dll KfX\r\n")
        out = os.path.join(t, "out")
        os.makedirs(out)
        rows = native_of(t, good)
        common_rows = read_common(common)
        got = gen(rows, common_rows, out, xp_version=False)
        if got != (7 + len(DATA_EXPORTS) + len(FORMAT_REPLACEMENTS) + len(OVERRIDE_EXTRA), 2):
            return "counts %r" % (got,)

        def text(name):
            with open(os.path.join(out, name), newline="") as f:
                return f.read()

        with open(os.path.join(out, "wkw120-exports.txt"), "rb") as f:
            exp = f.read()
        if exp != (b"HalForm\r\nIoApprox\r\nIoForm\r\nIoLock\r\nIoTable\r\nMmVerify\r\nIoIsWdmVersionAvailable\r\n" +
                   b"".join(n.encode("ascii") + b"\r\n" for n in FORMAT_REPLACEMENTS) +
                   b"".join(n.encode("ascii") + b"\r\n" for n in sorted(OVERRIDE_EXTRA) + list(DATA_EXPORTS))):
            return "export list %r" % exp
        # No ordinals: the stub's import library then binds by name, so a
        # changed export set never moves an adopted driver's binding.
        if "    HalForm=W120X_HalForm\n" not in text("wkw120.def") or \
           "    IoIsWdmVersionAvailable=W120X_IoIsWdmVersionAvailable\n" not in text("wkw120.def") or \
           "    IoConnectInterrupt=W120X_IoConnectInterrupt\n" not in text("wkw120.def") or \
           "    WkW120Initialize=_WkW120Initialize@0\n" not in text("wkw120.def") or \
           "    MmHighestUserAddress=WkW120HighestUserAddress DATA\n" not in text("wkw120.def") or \
           any(name in text("wkw120x.asm") for name in DATA_EXPORTS) or " @" in text("wkw120.def"):
            return "def %r" % text("wkw120.def")
        if "jmp     dword [TARGETS + 4*0]" not in text("wkw120x.asm") or \
           "jmp     dword [TARGETS + 4*6]" not in text("wkw120x.asm"):
            return "thunks"
        tab = text("wkw120tab.c")
        if '    { "HalForm", 1, 0, 0, 0 },' not in tab or \
           '    { "IoTable", 0, 0, 0, 0 },' not in tab or \
           '    { "IoApprox", 2, 0, 3, 0 },' not in tab or \
           '    { "MmVerify", 0, 0, 2, 0 },' not in tab or \
           '    { "IoIsWdmVersionAvailable", 1, 0, 0, 1 },' not in tab or \
           '    { "IoConnectInterrupt", 1, 1, 0, 1 },' not in tab or \
           '    { "MmMapLockedPages", 1, 1, 0, 1 },' not in tab or \
           "PVOID W120Target[%d];" % (7 + len(FORMAT_REPLACEMENTS) + len(OVERRIDE_EXTRA)) not in tab:
            return "table"
        if "ULONG WkW120Complete2000 = 1;" not in tab:
            return "the 2000 set not marked complete"
        sets = text("wkw120-sets.txt")
        if "[98 FE] complete=1\r\n" not in sets or "option IoApprox kernel/wkw120opt.c\r\n" not in sets or \
           "default MmVerify kernel/wdmsvc.c\r\n" not in sets or "option MmVerify kernel/wkw120opt.c\r\n" not in sets:
            return "sets %r" % sets
        if "__imp__KeX" not in text("wkw120imp.asm") or \
           "dd      1" not in text("wkw120imp.asm") or \
           "_WkW120Imports:" not in text("wkw120imp.asm"):
            return "imports"
        if "LIBRARY ntoskrnl.exe" not in text("ntoskrnl.def") or \
           "LIBRARY hal.dll" not in text("hal.def"):
            return "import defs"
        # A section 4.4 name is a form of wkw120.c answered on 2000 and an
        # override there, its 98-family approximation kept, and stays out of
        # the 98-family list.
        rows = native_of(t, "NTOSKRNL.EXE,IoFreeErrorLogEntry,absent,absent,absent,absent,absent,absent,absent,"
                            "system-object,-,kernel/wkw120.c,none,none,none,exact,e,kernel/wkw120opt.c\r\n")
        if not override_out_of_98(rows):
            return "a section 4.4 name with a 98 state is in the 98-family list"
        if gen(rows, common_rows, out, xp_version=False) != (2 + len(DATA_EXPORTS) + len(FORMAT_REPLACEMENTS) + len(OVERRIDE_EXTRA), 2):
            return "did not export a section 4.4 name"
        if '    { "IoFreeErrorLogEntry", 1, 1, 1, 1 },' not in text("wkw120tab.c") or \
           "ULONG WkW120Complete2000 = 1;" not in text("wkw120tab.c"):
            return "the section 4.4 name's row %r" % text("wkw120tab.c")
        rows = native_of(t, "NTOSKRNL.EXE,MmMapLockedPagesSpecifyCache,absent,absent,absent,present,present,present,present,"
                            "system-object,-,kernel/wkw120.c,partial,partial,partial,-,f,-\r\n")
        gen(rows, common_rows, out, xp_version=False)
        if '    { "MmMapLockedPagesSpecifyCache", 1, 0, 0, 1 },' not in text("wkw120tab.c") or \
           text("wkw120-sets.txt").count("MmMapLockedPagesSpecifyCache kernel/wkw120.c") != 3:
            return "MDL cache override or 98 bindings"
        # A name with no form and no approximation is refused.
        rows = native_of(t, "NTOSKRNL.EXE,IoNoForm,absent,absent,absent,absent,absent,absent,absent,"
                            "system-object,-,-,none,none,none,exact,e,-\r\n")
        if not _refused(gen, rows, common_rows, out):
            return "took a name with no form and no approximation"
        # The maintainer-approved event-state form is bound on all three systems.
        rows = native_of(t, "NTOSKRNL.EXE,KeReadStateEvent,absent,absent,absent,present,present,present,present,"
                            "system-object,-,kernel/wkw120.c,partial,partial,partial,-,r,-\r\n")
        sets = binding_sets(rows, ["KeReadStateEvent"])
        for system in SYSTEMS[:3]:
            default, opted, scoped, complete = sets[system]
            if default != {"KeReadStateEvent": "kernel/wkw120.c"} or opted != default or scoped or not complete:
                return "the approved event-state form is missing on " + system
        # A held name is bound on no 98-family system and leaves its set
        # incomplete.
        rows = native_of(t, "NTOSKRNL.EXE,IoTestHeld,absent,absent,absent,present,present,present,present,"
                            "system-object,-,kernel/wkw120.c,exact,exact,exact,-,r,-\r\n")
        with patch.dict(globals(), HELD98=frozenset({"IoTestHeld"})):
            sets = binding_sets(rows, ["IoTestHeld"])
        if any(sets[system] != ({}, {}, {}, False) for system in SYSTEMS[:3]):
            return "a held name bound or its set complete"
        # A refused name (record 0109) is bound nowhere on the 98 family but
        # leaves the set complete (maintainers: "Level, skip refused").
        with patch.dict(globals(), HELD98=frozenset({"IoTestHeld"}), REFUSED_98=frozenset({"IoTestHeld"})):
            sets = binding_sets(rows, ["IoTestHeld"])
        if any(sets[system] != ({}, {}, {}, True) for system in SYSTEMS[:3]):
            return "a refused name bound or its set left incomplete"
        # The wdmcpu.c name is a form of wkw120.c and is exported.
        rows = native_of(t, "NTOSKRNL.EXE,ExIsProcessorFeaturePresent,absent,absent,absent,present,present,present,present,"
                            "portable,-,kernel/wdmcpu.c,exact,exact,exact,-,f,-\r\n")
        if gen(rows, common_rows, out, xp_version=False) != (2 + len(DATA_EXPORTS) + len(FORMAT_REPLACEMENTS) + len(OVERRIDE_EXTRA), 2):
            return "did not export a wdmcpu.c name"
        # An Over name outside the boot import set is refused.
        rows = native_of(t, "NTOSKRNL.EXE,IoForm,absent,present,present,present,present,present,present,"
                            "portable,KeMissing,kernel/wkw120.c,exact,-,-,-,a,-\r\n")
        if not _refused(gen, rows, common_rows, out):
            return "took an Over name outside the boot import set"
        excluded = native_of(t, good.replace(",KeX,", ",IoWMIWriteEvent,", 1))
        if not _refused(gen, excluded, common_rows + [("ntoskrnl.exe", "IoWMIWriteEvent")], out):
            return "a supplied row depends on an excluded WMI forwarder"

        # A set name the export list lacks is refused.
        rows = native_of(t, good)
        names = [n for n, r in exported_rows(rows)] + [LEVEL]
        if not _refused(binding_sets, rows, [n for n in names if n != "IoApprox"]):
            return "took a set name not exported"
    # Use the same list inputs as the VxD build, including further entries.
    # The Windows 2000 binding sets still describe the routine inventory.
    tracked = read_native(NATIVE) + xp98_rows()
    tracked_common = read_common(COMMON)
    exported = ([n for n, r in exported_rows(tracked)] + [LEVEL] + list(FORMAT_REPLACEMENTS) +
                list(XP_VERSION_9X + XP_BUS_9X + XP_MEMORY_9X))
    if not override_out_of_98(tracked):
        return "an override name is in the 98-family list"
    if wkw120list.WAIT_READING:
        return "a question 502 reading gate remains"
    entries98 = [e for e in wkw120list.names() if e["library"].upper() == "WKW120.SYS"]
    data_entries = {e["name"] for e in entries98 if e["module"] == "ntoskrnl.exe"}
    if DATA_EXPORTS.keys() - data_entries:
        return "the 98-family list lacks the kernel data export"
    base98 = [e["name"] for e in entries98
              if not e["flags"] & (wkw120list.W120_600 | wkw120list.W120_THREAD_GROUP)]
    names98 = set(base98)
    expected = (155 + len(XP_DEBUG) + len(FORMAT_REPLACEMENTS) + len(xp98_rows()) + len(XP98_HELD)
                + len(wkw120list.XP_EXTRA) - len(wkw120list.LEGACY_XP_EXTRA))
    if len(names98) != expected or len(base98) != len(names98):
        return "the 98-family supplement list does not have %d distinct names" % expected
    version98 = [e for e in entries98 if e["name"] in wkw120list.VERSION_600]
    if ({e["name"] for e in version98} != wkw120list.VERSION_600 or any(
            e["flags"] != (0 if e["name"] == "PsGetVersion"
                           else wkw120list.W120_OPTION) for e in version98)):
        return ("PsGetVersion must register without an option and the two Rtl "
                "version forms with either option")
    tier = wkw120list.native600(tracked, wkw120list.tier600())
    if {e["name"] for e in entries98 if e["flags"] & wkw120list.W120_600} != set(tier) - set(base98):
        return "the 98-family 6.00 list differs from the image's additional names"
    forms98 = {r["Name"] for r in xp98_rows()}
    if not forms98 <= names98 or not forms98 - REFUSED_98 <= set(exported):
        return "the extra 98-family forms are missing from the list or library"
    refused = REFUSED_98 | set(wkw120list.XP_CONTIGUOUS) | {name for _, name in XP98_HELD}
    # The data alias has its own export path. The 2000 stub also needs
    # RtlCopyMemory and the private WMI thunks.
    # PsGetVersion is already in exported_rows via xp98_rows. Only the
    # two Rtl version forms need the additional XP_VERSION_9X entries.
    private2000 = {"RtlCopyMemory"} | WMI_CONSUMERS_98
    expected_exports = (names98 - refused - DATA_EXPORTS.keys()) | private2000
    expected_exports |= set(XP_MEMORY_9X) & refused  # direct thunks refuse the same calls
    if set(exported) != expected_exports:
        return "the export set differs: %r" % sorted(set(exported) ^ expected_exports)
    sets = binding_sets(tracked, exported)
    # The gate covers native.csv's level inventory; the XP additions are
    # outside it, in the VxD too (record 0063, section 4).
    gate = binding_sets(read_native(NATIVE), exported)
    if not all(gate[s][3] for s in SYSTEMS[:3]):
        return "a 98-family opted-in set is incomplete although only refused names are missing"
    for system in SYSTEMS[:3]:
        default, opted, scoped, complete = sets[system]
        if any(opted.get(name) != APPROX_FILE or name in default or name in scoped
               for name in RESERVED_MAPPING_98):
            return "the reserved mappings must be option-only on " + system
        if set(opted) & wkw120list.REMOVE_LOCK != wkw120list.REMOVE_LOCK:
            return "the opted-in remove-lock set is incomplete on " + system
        if set(default) & wkw120list.REMOVE_LOCK != (wkw120list.REMOVE_LOCK if system == "98 FE" else set()):
            return "the default remove-lock set changed on " + system
    if not sets["2000"][3]:
        return "the 2000 set not complete with the section 4.4 forms"
    if any(sets["2000"][1].get(name) != APPROX_FILE or name in sets["2000"][0]
           for name in RESERVED_MAPPING_98 | WMI_CONSUMERS_98):
        return "the 2000 reserved mappings and WMI consumers must remain option-only"
    if len([n for n in sets["2000"][1] if sets["2000"][1][n] == APPROX_FILE]) != 26:
        return "the 2000 option names are not 26"
    # The linked image's check: an image exporting the list and the private
    # exports taken; one missing a listed name, one with a name not listed,
    # and one with no export directory refused.
    private = [name for name, _ in PRIVATE] + list(THREAD_PRIVATE)
    if check_image(synthetic_image(exported + private), exported) is not None:
        return "an image exporting the list refused"
    if image_exports(synthetic_image(["A", "Bc"])) != ["A", "Bc"]:
        return "the export directory misread"
    if check_image(synthetic_image([n for n in exported if n != "CmRegisterCallback"] + private), exported) is None:
        return "an image missing a listed name taken"
    if check_image(synthetic_image(exported + private + ["Extra"]), exported) is None:
        return "an image with a name not listed taken"
    if check_image(synthetic_image([]), exported) is None:
        return "an image with no export taken"
    candidate_exports = exported + private + list(CANDIDATE_THREAD_PRIVATE)
    if check_image(synthetic_image(candidate_exports), exported, thread_candidate=True):
        return "candidate image must have its thread provider log setter"
    if not check_image(synthetic_image(exported + private), exported, thread_candidate=True):
        return "candidate image accepted without its thread provider log setter"
    if not check_image(synthetic_image(candidate_exports), exported):
        return "normal image accepted the candidate log setter"
    route_exports = candidate_exports + list(ROUTE_THREAD_PRIVATE)
    route_image = synthetic_image(route_exports)
    if check_image(route_image, exported, route_threads=True) or not check_image(route_image, exported):
        return "the linked-image check did not distinguish the route build"
    for name in ROUTE_THREAD_PRIVATE:
        if check_image(synthetic_image([n for n in route_exports if n != name]),
                       exported, route_threads=True) is None:
            return "the route image passed without " + name
    image = synthetic_imports()
    check_boot_imports(image, ("X",), ("Y",))
    truncated = bytearray(image)
    # Keep X and its hint inside the section, with its NUL just outside.
    struct.pack_into("<I", truncated, 0x58 + 224 + 16, 0x113)
    try:
        check_boot_imports(truncated, ("X",))
    except GenError as failure:
        if "unterminated import name" not in str(failure):
            return str(failure)
    else:
        return "boot import check read an import name past its section"
    try:
        check_boot_imports(image, ("Y",))
    except GenError as failure:
        if "missing ntoskrnl.exe boot IAT names: Y" not in str(failure):
            return str(failure)
    else:
        return "a HAL import satisfied a kernel boot IAT requirement"
    try:
        check_boot_imports(image, ("X",), ("X",))
    except GenError as failure:
        if "missing hal.dll boot IAT names: X" not in str(failure):
            return str(failure)
    else:
        return "a kernel import satisfied a HAL boot IAT requirement"
    for offset, word, error in (
        (0x58 + 196, 20, "uncovered IAT slots"),
        (0x200 + 0xD0, 0x1118, "IAT and lookup differ"),
        (0x200 + 0xD4, 0x1110, "IAT and lookup differ"),
        (0x200 + 0xA0, 0x10E0, "duplicate boot import module"),
    ):
        changed = bytearray(image)
        struct.pack_into("<I", changed, offset, word)
        try:
            check_boot_imports(changed)
        except GenError as failure:
            if error in str(failure):
                continue
        return "boot import check did not identify " + error
    for name, (_, width, initial, writable) in DATA_EXPORTS.items():
        data_image = synthetic_data_export(name)
        check_data_export(data_image, name)
        for offset, value in (
            (0x288, initial ^ 1),
            (0x58 + 224 + 36, 0x40000040 if writable else 0xC0000040),
        ):
            changed = bytearray(data_image)
            struct.pack_into("<I", changed, offset, value)
            try:
                check_data_export(changed, name)
            except GenError:
                continue
            return "data export accepted incorrect contents or writability for " + name
        if width == 1:
            data_image[0x289] = 0xff
            check_data_export(data_image, name)
    data_image = synthetic_data_export()
    for offset, word, error in (
        (0x280, 0x2000, "invalid contents or section"),
        (0x280, 0x1040, "forwarded data export"),
        (0x288, 0, "invalid contents or section"),
        (0x58 + 224 + 36, 0x40000040, "invalid contents or section"),
        (0x58 + 224 + 36, 0x42000040, "invalid contents or section"),
    ):
        changed = bytearray(data_image)
        struct.pack_into("<I", changed, offset, word)
        try:
            check_data_export(changed)
        except GenError as failure:
            if error in str(failure):
                continue
        return "data export check did not identify " + error

    with tempfile.TemporaryDirectory() as t:
        _, count = gen(tracked, tracked_common, t, tier, detectors=wkw120list.names())
        with open(os.path.join(t, "wkw120-sets.txt"), encoding="ascii") as f:
            headers = [line.strip() for line in f if line.startswith("[") and not line.startswith("[2000]")]
        expected_headers = ["[%s%s] complete=1" % (system, suffix)
                            for suffix in ("", " WDM 6.00") for system in SYSTEMS[:3]]
        if headers != expected_headers:
            return "98-family completeness headers: %r" % headers
        with open(os.path.join(t, "wkw120-exports.txt"), encoding="ascii") as f:
            listed = set(f.read().splitlines())
            missing = {e["name"] for e in entries98 if not e["flags"] & wkw120list.W120_THREAD_GROUP}
            missing -= refused | wkw120list.REFUSED_600_98 | listed
        with open(os.path.join(t, "wkw120.def"), encoding="ascii") as f:
            definition = set(f.read().splitlines())
        for name, decor in zip(wkw120list.THREAD_GROUP,
                              ("32", "20", "24", "16", "4", "4", "28", "4", "4", "12")):
            alias = "WkW120Thread_" + name
            prefix = "@" if name.startswith("Obf") else "_"
            if name in listed or "    %s=%s%s@%s PRIVATE" % (alias, prefix, alias, decor) not in definition:
                return "thread override leaked publicly or was misdecorated: " + name
        # Both x86 adapters take a context and one word-sized argument.
        for name in ("WkW120ThreadAllocate", "WkW120ThreadFree"):
            if name in listed or "    %s=_%s@8 PRIVATE" % (name, name) not in definition:
                return "thread pool adapter leaked publicly or was misdecorated: " + name
        route_aliases = {
            "    WkW120RouteThreadQueryV1=_WkW120RouteThreadQueryV1@4 PRIVATE",
            "    WkW120Thread_Stopping=_WkW120Thread_Stopping@8 PRIVATE",
        }
        candidate_aliases = {"    WkW120SetThreadPrintLog=_WkW120SetThreadPrintLog@4 PRIVATE"}
        if (route_aliases | candidate_aliases) & definition:
            return "candidate or route thread aliases leaked into the ordinary build"
        gen(tracked, tracked_common, t, tier, detectors=wkw120list.names(), thread_candidate=True)
        with open(os.path.join(t, "wkw120.def"), encoding="ascii") as f:
            if set(f.read().splitlines()) != definition | candidate_aliases:
                return "candidate log setter missing, public or misdecorated"
        gen(tracked, tracked_common, t, tier, detectors=wkw120list.names(), route_threads=True)
        with open(os.path.join(t, "wkw120.def"), encoding="ascii") as f:
            if set(f.read().splitlines()) != definition | candidate_aliases | route_aliases:
                return "route thread aliases missing, public or misdecorated"
        irql = ("hal.dll", "KeGetCurrentIrql")
        try:
            gen(tracked, [p for p in tracked_common if p != irql] + [("ntoskrnl.exe", irql[1])],
                t, tier, detectors=wkw120list.names(), route_threads=True)
        except GenError as exc:
            if str(exc) != "thread originals missing from the HAL boot IAT: KeGetCurrentIrql":
                return str(exc)
        else:
            return "accepted the route group without the HAL IRQL import"
        for name in ("ObReferenceObjectByPointer", "ExAllocatePoolWithTag", "ExFreePool"):
            try:
                gen(tracked, [p for p in tracked_common if p != ("ntoskrnl.exe", name)],
                    t, tier, detectors=wkw120list.names())
            except GenError as exc:
                if str(exc) != "thread originals missing from the boot IAT: " + name:
                    return str(exc)
            else:
                return "accepted a thread group with an incomplete boot IAT: " + name
        if missing:
            return "98-family bindings missing from the export list: " + ", ".join(sorted(missing))
        if listed & wkw120list.REFUSED_600_98:
            return "a refused 6.00 name is exported: " + ", ".join(sorted(listed & wkw120list.REFUSED_600_98))
        if count != 397:
            return "boot import set is %d pairs, wanted 397" % count
        for module, expected in (("ntoskrnl", 360), ("hal", 37)):
            with open(os.path.join(t, module + ".def"), encoding="ascii") as f:
                names = f.read().splitlines()[2:]
            if len(names) != expected:
                return "%s boot import definition has %d names, wanted %d" % (module, len(names), expected)
        for generated in ("ntoskrnl.def", "wkw120imp.asm"):
            with open(os.path.join(t, generated), encoding="ascii") as f:
                text = f.read()
            for name in ("IoWMIAllocateInstanceIds", "IoWMIRegistrationControl",
                         "IoWMISuggestInstanceName", "IoWMIWriteEvent"):
                if name in text:
                    return "%s includes %s, which cannot bind at boot" % (generated, name)
        detectors = wkw120list.names()
        for row in detectors:
            if row["name"] == "EtwRegister":
                row["flags"] |= wkw120list.W120_HELD
        gen(tracked, tracked_common, t, tier, detectors=detectors)
        # The tracked names as the release build generates them.
        rows = read_native(NATIVE) + xp98_rows()
        built = os.path.join(t, "built")
        os.makedirs(built)
        gen(rows, read_common(COMMON), built, wkw120list.native600(rows, wkw120list.tier600()),
            detectors=wkw120list.names(NATIVE), route_threads=True)
        released = def_exports(os.path.join(built, "wkw120.def"))
        failed = stub_hint_problem(released)
        if failed:
            return failed
        # Altered copies: an export that sorts before the stubs' last import
        # is refused, one that sorts after it is not.
        if not stub_hint_problem(released + ["WkW120Added"]):
            return "an export that moves the stubs' imports was taken"
        if stub_hint_problem(released + ["zWkW120Added"]):
            return "an export after the stubs' imports was refused"
        with open(os.path.join(t, "wkw120-sets.txt"), encoding="ascii") as f:
            headers = [line.strip() for line in f if line.startswith("[") and not line.startswith("[2000]")]
        if headers != expected_headers[:3] + [line[:-1] + "0" for line in expected_headers[3:]]:
            return "a held 6.00 name changed the 1.20 result or left 6.00 complete: %r" % headers
    return None


def _refused(fn, *args):
    try:
        fn(*args)
    except GenError:
        return True
    return False


def main(argv):
    if argv[1:] in (["selftest"], ["--self-test"]):
        failed = selftest()
        if failed:
            print("mkw120sys selftest FAILED: %s" % failed)
            return 1
        print("mkw120sys selftest passed")
        return 0
    ap = argparse.ArgumentParser(description="Generates WKW120.SYS's tables.")
    ap.add_argument("--native", default=NATIVE)
    ap.add_argument("--common", default=COMMON)
    ap.add_argument("--out", default=OUT)
    ap.add_argument("--check-image")
    ap.add_argument("--route-threads", action="store_true")
    ap.add_argument("--thread-candidate", action="store_true")
    a = ap.parse_args(argv[1:])
    if a.check_image:
        try:
            with open(os.path.join(a.out, "wkw120-exports.txt"), encoding="ascii") as f:
                listed = [line.strip() for line in f if line.strip()]
            with open(a.check_image, "rb") as f:
                data = f.read()
            check_boot_imports(data, THREAD_BOOT, THREAD_BOOT_HAL)
            for name in DATA_EXPORTS:
                check_data_export(data, name)
            failed = check_image(data, listed, a.route_threads, a.thread_candidate)
        except (OSError, GenError) as e:
            failed = str(e)
        if failed:
            print("mkw120sys: %s failed the linked-image check: %s" % (a.check_image, failed))
            return 1
        print("mkw120sys: %s covers its boot IAT and exports the %d listed names and the private exports" % (a.check_image, len(listed)))
        return 0
    try:
        os.makedirs(a.out, exist_ok=True)
        rows = read_native(a.native)
        if os.path.abspath(a.native) == os.path.abspath(NATIVE):
            rows += xp98_rows()
        tier = wkw120list.native600(rows, wkw120list.tier600())
        names, imports = gen(rows, read_common(a.common), a.out, tier,
                             detectors=wkw120list.names(a.native), route_threads=a.route_threads,
                             thread_candidate=a.thread_candidate)
        if os.path.abspath(a.native) == os.path.abspath(NATIVE) and a.route_threads and not a.thread_candidate:
            failed = stub_hint_problem(def_exports(os.path.join(a.out, "wkw120.def")))
            if failed:
                raise GenError(failed)
    except (GenError, OSError, ValueError) as e:
        print("mkw120sys FAILED: %s" % e)
        return 1
    print("mkw120sys: %d exports, %d imports to %s" % (names, imports, a.out))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
