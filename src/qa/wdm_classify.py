"""Classify every page of evidence/wdm-surface.csv for the WINWDM driver host.

Writes evidence/wdm-classification.csv with one row per documentation page:

  status   implemented-sdk     the static SDK or VMM adapter provides it (earlier inventory)
           implemented-host    WDMHOST.SYS exports it to hosted drivers
           native              every NT 3.1 - 4.0 kernel/HAL exports it; the host links hosted
                               drivers to the kernel's own routine
           header              a macro or inline routine of wdm.h compiled into the driver itself
           planned             a routine a legacy WDM driver can import that is not provided yet
           not-applicable      a facility that pre-WDM NT and the host do not have and that WDM
                               1.x drivers do not use (CLFS, KTM, PoFx, ETW, ARM64, ...)
  basis    the rule that decided the status

The host's names are read from its export tables in src/host. Run from src/:
  python3 qa/wdm_classify.py
"""
import csv
import re
from collections import Counter
from pathlib import Path

SRC = Path(__file__).resolve().parents[1]
SURFACE = SRC / 'qa' / 'evidence' / 'wdm-surface.csv'
OUTPUT = SRC / 'qa' / 'evidence' / 'wdm-classification.csv'

# Facilities later than the WDM levels the host targets, or of other architectures.
NOT_APPLICABLE = [
    (r'^Clfs', 'Common Log File System (Vista CLFS.SYS)'),
    (r'^(Tm|ZwCreateTransaction|ZwOpenTransaction|ZwCommit|ZwRollback|ZwPrepare|ZwPrePrepare|ZwRecover|'
     r'ZwCreateEnlistment|ZwOpenEnlistment|ZwCreateResourceManager|ZwOpenResourceManager|'
     r'ZwGetNotificationResourceManager|ZwQueryInformation(Transaction|Enlistment|ResourceManager)|'
     r'ZwSetInformation(Transaction|Enlistment|ResourceManager)|ZwRead(Only)?Enlistment|ZwSinglePhaseReject|'
     r'ZwQueryInformationTransactionManager|ZwRollforwardTransactionManager|ZwCreateTransactionManager|'
     r'ZwOpenTransactionManager|ZwRecoverTransactionManager|ZwRecoverEnlistment|ZwRecoverResourceManager)',
     'Kernel Transaction Manager (Vista)'),
    (r'(Transaction|Enlistment|ResourceManager|Partition)', 'Kernel Transaction Manager or memory partitions (Vista+)'),
    (r'^PoFx', 'runtime power framework (Windows 8)'),
    (r'^(KeSrcu|KeRcu|Ke\w*Guarded\w*|Ke\w*BoundCallback|Ke\w*Nmi\w*|KeSetCoalescableTimer|KeQueryUnbiasedInterruptTime|'
     r'KeIpiGenericCall|KeInitializeThreadedDpc|KeFlushQueuedDpcs|Ke\w*ForDpc|Ke\w*Ex|KeQueryActiveGroupCount|'
     r'KeQueryMaximumGroupCount|KeQueryMaximumProcessorCount|KeQueryLogicalProcessorRelationship|KeQueryRuntimeThread|'
     r'KeSetImportanceDpc|KeSetTargetProcessorDpc|KzLowerIrql|KzRaiseIrql|Ke\w*InterruptSpinLock|KeMemoryBarrier)$',
     'kernel service of Windows XP or later'),
    (r'(Ksr|PropertyData|IoPriority|LinkShareAccess|ShareAccessEx|Iosb64|IrpEx|WorkItemEx|IoInitializeWorkItem|'
     r'IoUninitializeWorkItem|IoSizeofWorkItem|DeviceDirectory|DriverDirectory|DriverRegistryKey|InterfaceRegistryKey|'
     r'LastChance|IoSetStartIoAttributes|Is32bitProcess|^mmgetsystemroutineaddressex$|WithTag$|^ObRegisterCallbacks|'
     r'^ObUnRegisterCallbacks|DeferDelete|^ObReferenceObjectSafe|^ObCloseHandle|^PoCreatePowerLimit|^PoClearPowerRequest|'
     r'^PoCreatePowerRequest|^PoDeletePowerRequest|^PoSetPowerRequest|^PoQueryWatchdogTime|^PoRegisterPowerSetting|'
     r'^PoUnregisterPowerSetting|^PoSetSystemWake|^PoGetSystemWake|^PoEndDeviceBusy|^PoStartDeviceBusy|^PoSetDeviceBusyEx|'
     r'^PoSetSystemState|^PoGet|^PoRegisterPowerSettingCallback)', 'service of Windows XP or later'),
    (r'^(Etw|EtwWrite)', 'Event Tracing for Windows providers (Vista)'),
    (r'^Pcw', 'performance counter library (Windows 7)'),
    (r'^ARM64_|^_?(Read|Write)(Raw|NoFence|Acquire|Release)|^(Read|Write)\w*(Acquire|Release|NoFence|Raw)$'
     r'|^Barrier|^_Read|^_Write|^(Add|Sub|Or|And|Xor|Inc|Dec)\w*Raw',
     'ARM/ARM64 memory model or raw atomics'),
    (r'64$', '64-bit only intrinsic or x64 variant'),
    (r'^KeAcquireSpinLockRaiseToDpc$', 'entry point of non-x86 kernels (x86 uses KfAcquireSpinLock)'),
    (r'^(Iommu|IoGetIommu|DmaIommu|IoRegisterContainer|IoUnregisterContainer|IoReportInterruptActive|'
     r'IoReportInterruptInactive|IoGetAffinityInterrupt|IoConnectInterruptEx|IoDisconnectInterruptEx)',
     'Windows 7+ I/O manager extension'),
    (r'(GroupAffinity|ProcessorNumber|Node|ProcessorIndex|ProcessorCountEx|ActiveProcessorCount|'
     r'ProcessorGroup|GroupAwareness)', 'processor groups and NUMA (Windows 7)'),
    (r'^(KeSaveExtendedProcessorState|KeRestoreExtendedProcessorState|KeExpandKernelStackAndCallout|'
     r'KeQueryHardwareCounterConfiguration|KeSetHardwareCounterConfiguration|KeQueryTotalCycleTime|'
     r'KeInitializeCrashDumpHeader|KeAreAllApcsDisabled|KeGetRecommendedSharedDataAlignment|'
     r'KeEnterGuardedRegion|KeLeaveGuardedRegion|KeAreApcsDisabled|KeShouldYieldProcessor|'
     r'KeQueryInterruptTimePrecise|KeQuerySystemTimePrecise|KeQueryAuxiliaryCounterFrequency|'
     r'KeConvert|KeRegisterProcessorChangeCallback|KeDeregisterProcessorChangeCallback|KeInitializeTriageDumpDataArray|'
     r'KeAddTriageDumpDataBlock|KeQueryDpcWatchdogInformation|KeInvalidateRangeAllCaches|KeInvalidateAllCaches)',
     'kernel service of Vista or later'),
    (r'^(Wmi|IoWMI(?!RegistrationControl))', 'WMI data providers (no WMI on NT 3.x/4.0)'),
    (r'^(Se|Rtl\w*Sid|RtlCreateSecurityDescriptorRelative|ZwSetSecurityObject|ZwQuerySecurityObject|'
     r'ObGetObjectSecurity|ObReleaseObjectSecurity)', 'security subsystem (left to the native kernel)'),
    (r'^(Rtl\w*(Utf8|UTF8)|RtlIsNtDdiVersionAvailable|RtlIsServicePackVersionInstalled|RtlGetVersion|'
     r'RtlVerifyVersionInfo|VerSetConditionMask|RtlCheckPortableOperatingSystem|RtlSetPortableOperatingSystem|'
     r'RtlGetEnabledExtendedFeatures|RtlGetPersistedStateLocation|RtlQueryRegistryValueWithFallback|'
     r'RtlIncrementCorrelationVector|RtlExtendCorrelationVector|RtlInitializeCorrelationVector|'
     r'RtlValidateCorrelationVector|RtlRaiseCustomSystemEventTrigger|RtlQueryValidationRunlevel)',
     'run-time library routine of Vista or later'),
    (r'^(Ex\w*(Rundown|PushLock|Timer|Callback|ResourceHint|Ntddi|Kernel)\w*|ExSetFirmwareEnvironmentVariable|'
     r'ExGetFirmwareEnvironmentVariable|ExAllocatePool[23]|ExAllocatePoolZero|ExAllocatePoolUninitialized|'
     r'ExAllocatePoolQuotaZero|ExAllocatePoolPriorityZero|ExAllocatePoolQuotaUninitialized|'
     r'ExAllocatePoolPriorityUninitialized|ExAllocatePoolWithTagPriority|ExFreePool2|ExSecurePool|ExGetFirmwareType|'
     r'ExIsManufacturingModeEnabled|ExIsSoftBoot|ExQueryTimerResolution|ExSetTimerResolution|ExQueryDepthSList|'
     r'ExInitializeDriverRuntime|ExInitializeLookasideListEx|ExDeleteLookasideListEx|ExFlushLookasideListEx|'
     r'ExAllocateFromLookasideListEx|ExFreeToLookasideListEx|ExRegisterCallback|ExUnregisterCallback|'
     r'ExNotifyCallback|ExCreateCallback|ExEnterCriticalRegionAndAcquire\w*|ExReleaseResourceAndLeave\w*)$',
     'executive service of Windows 2000 SP4 or later'),
    (r'^(Mm\w*(Mdl|Partition|IoSpaceEx|Contiguous\w*Ex|Protect|Hot|Section|Cache|Secure|Prefetch|Advance|'
     r'NodeNumber|Large|Copy|IsDriver|Pages)\w*|MmMapLockedPagesWithReservedMapping|MmUnmapReservedMapping|'
     r'MmAllocateMappingAddress\w*|MmFreeMappingAddress|MmGetSystemRoutineAddressEx)$',
     'memory manager service of XP or later'),
    (r'^Io\w*(Ex2|ActivityId|Guid|Container|Boot|Csq\w*Ex|SiloContext|Silo|Iommu|DriverProxy|ReportRootDevice|'
     r'DeviceIdle|Telemetry|Unregister|Interrupt(Message|Active))\w*$', 'I/O manager service of XP or later'),
]

# Inline routines of the x86 wdm.h: the driver carries its own copy.
INLINE = re.compile(r'^(InitializeListHead|IsListEmpty|InsertHeadList|InsertTailList|RemoveHeadList|RemoveTailList|'
    r'RemoveEntryList|AppendTailList|PushEntryList|PopEntryList|InitializeSListHead|FirstEntrySList|QueryDepthSList|'
    r'Io(Copy|Skip)CurrentIrpStackLocation\w*|IoGet(Current|Next)IrpStackLocation|IoSetNextIrpStackLocation|'
    r'IoMarkIrpPending|IoSetCompletionRoutine|IoSizeOfIrp|IoSizeOfIrpEx|IoInitializeDpcRequest|IoRequestDpc|'
    r'IoSetCancelRoutine|IoGetFunctionCodeFromCtlCode|IoIsErrorUserInduced|IoAdjustStackSizeForRedirection|'
    r'ExInitializeFastMutex|ExInitializeWorkItem|KeInitializeCallbackRecord|KeGetCurrentProcessorNumber|'
    r'Rtl(Zero|Copy|Move|Fill|Equal)Memory|RtlSecureZeroMemory|RtlInitEmptyUnicodeString|RtlInitEmptyAnsiString|'
    r'RtlCheckBit|RtlRetrieveU(short|long)|RtlStoreU(short|long|longlong|longPtr)|RtlUlongByteSwap|'
    r'RtlUshortByteSwap|RtlUlonglongByteSwap|MmGetMdl\w*|MmGetSystemAddressForMdlSafe|MmInitializeMdl|'
    r'MmPrepareMdlForReuse|MmGetProcedureAddress|ExAllocateFrom(N)?PagedLookasideList|ExFreeTo(N)?PagedLookasideList|'
    r'Interlocked\w*Pointer|InterlockedAnd|InterlockedOr|InterlockedXor|KeQuerySystemTime|KeQueryTickCount|'
    r'IoDeassignArcName|IoAssignArcName|IoCallDriver|IoCompleteRequest|ObDereferenceObject|ObReferenceObject|'
    r'KdPrint|KdPrintEx|KdBreakPointWithStatus|KeFlushIoBuffers|RtlIsZeroLuid|IoGetRemainingStackSize)$')

HOST_TABLE_FILES = ['host/hkernel.c', 'host/hkernel2.c', 'host/pcadapter.c', 'host/hksusb.c']


def host_names():
    names = set()
    for f in HOST_TABLE_FILES:
        text = (SRC / f).read_text()
        names.update(re.findall(r'\b[EX]\("([A-Za-z_]\w*)"', text))
        names.update(re.findall(r'\b[EX]\(([A-Za-z_]\w*)\)', text))
        names.update(re.findall(r'\{ "([A-Za-z_]\w*)", \(PVOID\)', text))
    return names


def main():
    host = host_names()
    rows = list(csv.DictReader(SURFACE.open()))
    native_cols = [c for c in rows[0] if c.endswith('native export')]
    counts = Counter()
    with OUTPUT.open('w', newline='') as out:
        w = csv.writer(out, lineterminator='\n')
        w.writerow(['Documentation page', 'Identifier', 'Status', 'Basis'])
        for r in rows:
            ident, page = r['Identifier'], r['Documentation page']
            native = [r[c] == 'yes' for c in native_cols]
            if r['WINWDM implementation']:
                status, basis = 'implemented-sdk', r['WINWDM implementation']
            elif ident in host:
                status, basis = 'implemented-host', 'WDMHOST.SYS export' + (
                    ' (fallback where the kernel lacks it)' if any(native) else '')
            elif all(native):
                status, basis = 'native', 'exported by NT 3.1, 3.5, 3.51 and 4.0'
            elif r['WDK header token'] == 'yes' and re.fullmatch(r'[A-Z0-9_]+', ident):
                status, basis = 'header', 'macro of wdm.h'
            elif INLINE.match(ident):
                status, basis = 'header', 'inline routine or macro of the x86 wdm.h'
            else:
                for pattern, reason in NOT_APPLICABLE:
                    if re.search(pattern, ident):
                        status, basis = 'not-applicable', reason
                        break
                else:
                    some = [c.split()[0] for c, n in zip(native_cols, native) if n]
                    status = 'planned'
                    basis = ('exported only by ' + ' '.join(some)) if some else 'no NT 3.x/4.0 export'
            counts[status] += 1
            w.writerow([page, ident, status, basis])
    for k in ('implemented-sdk', 'implemented-host', 'native', 'header', 'planned', 'not-applicable'):
        print('%-17s %d' % (k, counts[k]))
    print('%-17s %d' % ('total', sum(counts.values())))


if __name__ == '__main__':
    main()
