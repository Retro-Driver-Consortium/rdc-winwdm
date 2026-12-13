/*
 * rdckmdfkernel.c - optional kernel routines and their downlevel behavior.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

/*
 * MmGetSystemRoutineAddress requires PASSIVE_LEVEL. Framework startup fills
 * the cache before publishing its client table, so callbacks can use it at
 * the IRQL allowed by each DDI, even when a routine was absent at startup.
 */
static PVOID Routines[RdcRoutineCount];

PVOID NTAPI RdcKmdfResolveRoutine(RDC_KMDF_ROUTINE index, PUNICODE_STRING name)
{
    Routines[index] = MmGetSystemRoutineAddress(name);
    return Routines[index];
}

VOID NTAPI RdcKmdfInitKernelRoutines(VOID)
{
    UNICODE_STRING names[] = {
        RTL_CONSTANT_STRING(L"ExAllocateTimer"),
        RTL_CONSTANT_STRING(L"ExSetTimer"),
        RTL_CONSTANT_STRING(L"ExCancelTimer"),
        RTL_CONSTANT_STRING(L"ExDeleteTimer"),
        RTL_CONSTANT_STRING(L"PoGetSystemWake"),
        RTL_CONSTANT_STRING(L"PoSetSystemWake"),
        RTL_CONSTANT_STRING(L"IoGetDevicePropertyData"),
        RTL_CONSTANT_STRING(L"IoSetDevicePropertyData"),
        RTL_CONSTANT_STRING(L"KdRefreshDebuggerNotPresent"),
        RTL_CONSTANT_STRING(L"KeGetCurrentProcessorIndex"),
    };
    ULONG i;

    C_ASSERT(RdcRoutineExAllocateTimer + RTL_NUMBER_OF(names) == RdcRoutineCount);
    for (i = 0; i < RTL_NUMBER_OF(names); ++i)
        RdcKmdfResolveRoutine((RDC_KMDF_ROUTINE)(RdcRoutineExAllocateTimer + i), &names[i]);
}

/* A missing PoFx provider cannot register a device, so its callbacks are idle. */

BOOLEAN NTAPI RdcKeSetCoalescableTimer(PKTIMER timer, LARGE_INTEGER due, ULONG period,
                                       ULONG delay, PKDPC dpc)
{
    typedef BOOLEAN (NTAPI *Routine)(PKTIMER, LARGE_INTEGER, ULONG, ULONG, PKDPC);
    Routine routine = (Routine)Routines[RdcRoutineKeSetCoalescableTimer];
    if (routine != NULL)
        return routine(timer, due, period, delay, dpc);
    return KeSetTimerEx(timer, due, (LONG)period, dpc);
}

NTSTATUS NTAPI RdcPoFxRegisterDevice(PDEVICE_OBJECT device, PPO_FX_DEVICE settings,
                                     POHANDLE *handle)
{
    typedef NTSTATUS (NTAPI *Routine)(PDEVICE_OBJECT, PPO_FX_DEVICE, POHANDLE *);
    Routine routine = (Routine)Routines[RdcRoutinePoFxRegisterDevice];
    if (routine != NULL)
        return routine(device, settings, handle);
    *handle = NULL;
    return STATUS_NOT_SUPPORTED;
}

VOID NTAPI RdcPoFxStartDevicePowerManagement(POHANDLE handle)
{
    typedef VOID (NTAPI *Routine)(POHANDLE);
    Routine routine = (Routine)Routines[RdcRoutinePoFxStartDevicePowerManagement];
    if (routine != NULL)
        routine(handle);
}

VOID NTAPI RdcPoFxUnregisterDevice(POHANDLE handle)
{
    typedef VOID (NTAPI *Routine)(POHANDLE);
    Routine routine = (Routine)Routines[RdcRoutinePoFxUnregisterDevice];
    if (routine != NULL)
        routine(handle);
}

VOID NTAPI RdcPoFxReportDevicePoweredOn(POHANDLE handle)
{
    typedef VOID (NTAPI *Routine)(POHANDLE);
    Routine routine = (Routine)Routines[RdcRoutinePoFxReportDevicePoweredOn];
    if (routine != NULL)
        routine(handle);
}

VOID NTAPI RdcPoFxCompleteDevicePowerNotRequired(POHANDLE handle)
{
    typedef VOID (NTAPI *Routine)(POHANDLE);
    Routine routine = (Routine)Routines[RdcRoutinePoFxCompleteDevicePowerNotRequired];
    if (routine != NULL)
        routine(handle);
}

VOID NTAPI RdcPoFxActivateComponent(POHANDLE handle, ULONG component, ULONG flags)
{
    typedef VOID (NTAPI *Routine)(POHANDLE, ULONG, ULONG);
    Routine routine = (Routine)Routines[RdcRoutinePoFxActivateComponent];
    if (routine != NULL)
        routine(handle, component, flags);
}

VOID NTAPI RdcPoFxIdleComponent(POHANDLE handle, ULONG component, ULONG flags)
{
    typedef VOID (NTAPI *Routine)(POHANDLE, ULONG, ULONG);
    Routine routine = (Routine)Routines[RdcRoutinePoFxIdleComponent];
    if (routine != NULL)
        routine(handle, component, flags);
}

VOID NTAPI RdcPoFxCompleteIdleState(POHANDLE handle, ULONG component)
{
    typedef VOID (NTAPI *Routine)(POHANDLE, ULONG);
    Routine routine = (Routine)Routines[RdcRoutinePoFxCompleteIdleState];
    if (routine != NULL)
        routine(handle, component);
}

VOID NTAPI RdcPoFxCompleteIdleCondition(POHANDLE handle, ULONG component)
{
    typedef VOID (NTAPI *Routine)(POHANDLE, ULONG);
    Routine routine = (Routine)Routines[RdcRoutinePoFxCompleteIdleCondition];
    if (routine != NULL)
        routine(handle, component);
}

VOID NTAPI RdcPoFxSetDeviceIdleTimeout(POHANDLE handle, ULONGLONG timeout)
{
    typedef VOID (NTAPI *Routine)(POHANDLE, ULONGLONG);
    Routine routine = (Routine)Routines[RdcRoutinePoFxSetDeviceIdleTimeout];
    if (routine != NULL)
        routine(handle, timeout);
}

PEX_TIMER NTAPI RdcExAllocateTimer(PEXT_CALLBACK callback, PVOID context, ULONG attributes)
{
    typedef PEX_TIMER (NTAPI *Routine)(PEXT_CALLBACK, PVOID, ULONG);
    Routine routine = (Routine)Routines[RdcRoutineExAllocateTimer];
    if (routine != NULL && Routines[RdcRoutineExSetTimer] != NULL &&
        Routines[RdcRoutineExCancelTimer] != NULL &&
        Routines[RdcRoutineExDeleteTimer] != NULL)
        return routine(callback, context, attributes);
    return NULL;
}

BOOLEAN NTAPI RdcExSetTimer(PEX_TIMER timer, LONGLONG due, LONGLONG period,
                            PEXT_SET_PARAMETERS params)
{
    typedef BOOLEAN (NTAPI *Routine)(PEX_TIMER, LONGLONG, LONGLONG, PEXT_SET_PARAMETERS);
    Routine routine = (Routine)Routines[RdcRoutineExSetTimer];
    if (routine != NULL && timer != NULL)
        return routine(timer, due, period, params);
    return FALSE;
}

BOOLEAN NTAPI RdcExCancelTimer(PEX_TIMER timer, PEXT_CANCEL_PARAMETERS params)
{
    typedef BOOLEAN (NTAPI *Routine)(PEX_TIMER, PEXT_CANCEL_PARAMETERS);
    Routine routine = (Routine)Routines[RdcRoutineExCancelTimer];
    if (routine != NULL && timer != NULL)
        return routine(timer, params);
    return FALSE;
}

BOOLEAN NTAPI RdcExDeleteTimer(PEX_TIMER timer, BOOLEAN cancel, BOOLEAN wait,
                               PEXT_DELETE_PARAMETERS params)
{
    typedef BOOLEAN (NTAPI *Routine)(PEX_TIMER, BOOLEAN, BOOLEAN, PEXT_DELETE_PARAMETERS);
    Routine routine = (Routine)Routines[RdcRoutineExDeleteTimer];
    if (routine != NULL && timer != NULL)
        return routine(timer, cancel, wait, params);
    return FALSE;
}

BOOLEAN NTAPI RdcPoGetSystemWake(PIRP irp)
{
    typedef BOOLEAN (NTAPI *Routine)(PIRP);
    Routine routine = (Routine)Routines[RdcRoutinePoGetSystemWake];
    if (routine != NULL)
        return routine(irp);
    return FALSE;
}

VOID NTAPI RdcPoSetSystemWake(PIRP irp)
{
    typedef VOID (NTAPI *Routine)(PIRP);
    Routine routine = (Routine)Routines[RdcRoutinePoSetSystemWake];
    if (routine != NULL)
        routine(irp);
}

NTSTATUS NTAPI RdcIoGetDevicePropertyData(PDEVICE_OBJECT device, const DEVPROPKEY *key,
                                          LCID locale, ULONG flags,
                                          ULONG size, PVOID data, PULONG needed, PDEVPROPTYPE type)
{
    typedef NTSTATUS (NTAPI *Routine)(PDEVICE_OBJECT, const DEVPROPKEY *, LCID, ULONG, ULONG,
                                      PVOID, PULONG, PDEVPROPTYPE);
    Routine routine = (Routine)Routines[RdcRoutineIoGetDevicePropertyData];
    if (routine != NULL)
        return routine(device, key, locale, flags, size, data, needed, type);
    return STATUS_NOT_SUPPORTED;
}

NTSTATUS NTAPI RdcIoSetDevicePropertyData(PDEVICE_OBJECT device, const DEVPROPKEY *key,
                                          LCID locale, ULONG flags,
                                          DEVPROPTYPE type, ULONG size, PVOID data)
{
    typedef NTSTATUS (NTAPI *Routine)(PDEVICE_OBJECT, const DEVPROPKEY *, LCID, ULONG,
                                      DEVPROPTYPE, ULONG, PVOID);
    Routine routine = (Routine)Routines[RdcRoutineIoSetDevicePropertyData];
    if (routine != NULL)
        return routine(device, key, locale, flags, type, size, data);
    return STATUS_NOT_SUPPORTED;
}

BOOLEAN NTAPI RdcKdRefreshDebuggerNotPresent(VOID)
{
    typedef BOOLEAN (NTAPI *Routine)(VOID);
    Routine routine = (Routine)Routines[RdcRoutineKdRefreshDebuggerNotPresent];
    if (routine != NULL)
        return routine();
    return KD_DEBUGGER_NOT_PRESENT;
}

ULONG NTAPI RdcKeGetCurrentProcessorIndex(VOID)
{
    typedef ULONG (NTAPI *Routine)(VOID);
    Routine routine = (Routine)Routines[RdcRoutineKeGetCurrentProcessorIndex];
    if (routine != NULL)
        return routine();
#ifdef _AMD64_
    /* WDK 7.1 ntddk.h's pre-Win7 KeGetCurrentProcessorNumber inline.
     * NT_PROCESSOR_GROUPS hides it when compiling against Win7 declarations. */
    return (ULONG)__readgsbyte(0x184);
#else
    return KeGetCurrentProcessorNumber();
#endif
}
