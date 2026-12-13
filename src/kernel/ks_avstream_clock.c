/* Reference clocks, correlated time and clock events (record 0050).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "ks_avstream_private.h"

#ifndef WK_AVS_NATIVE
/* The W2K x86 DDK reads the exported KeTickCount data. All four early NT
 * kernels and WINWDM also export the callable form, including NT 3.1. */
#undef KeQueryTickCount
NTKERNELAPI VOID NTAPI KeQueryTickCount(PLARGE_INTEGER ticks);
#endif

typedef struct {
    IKsReferenceClock Interface;
    AVS_OBJECT *Pin;
    LONG Refs;
    KSPIN_LOCK Lock;
    WORK_QUEUE_ITEM ReleaseWork;
} AVS_CLOCK;

static const GUID unknownId = { 0, 0, 0, {0xc0,0,0,0,0,0,0,0x46} };
static const GUID clockEvents = { STATIC_KSEVENTSETID_Clock };

static LONGLONG tickTime(VOID)
{
#ifdef WK_AVS_NATIVE
    /* The 2000 DDK's interrupt time gives the tick-based clock in 100 ns
     * units and is callable through the supplement's common import set. */
    return (LONGLONG)KeQueryInterruptTime();
#else
    LARGE_INTEGER ticks;
    KeQueryTickCount(&ticks);
    return RtlExtendedIntegerMultiply(ticks, KeQueryTimeIncrement()).QuadPart;
#endif
}

static const KSCLOCK_DISPATCH *clockDispatch(AVS_OBJECT *pin)
{
    const KSPIN_DESCRIPTOR_EX *desc = pin->Public.Pin.Descriptor;
    return (desc->Flags & KSPIN_FLAG_IMPLEMENT_CLOCK) && desc->Dispatch ? desc->Dispatch->Clock : NULL;
}

static VOID doneClockCall(AVS_OBJECT *pin)
{
    KIRQL old;
    KeAcquireSpinLock(&pin->StreamLock, &old);
    if (!--pin->ClockCalls) KeSetEvent(&pin->ClockIdle, IO_NO_INCREMENT, FALSE);
    KeReleaseSpinLock(&pin->StreamLock, old);
}

static NTSTATUS clockReading(AVS_OBJECT *pin, BOOLEAN physical, PKSCORRELATED_TIME time, PKSSTATE state)
{
    const KSCLOCK_DISPATCH *driver;
    KIRQL old;
    LARGE_INTEGER system;
    LONGLONG now;
    KeAcquireSpinLock(&pin->StreamLock, &old);
    if (pin->ClockClosed) {
        KeReleaseSpinLock(&pin->StreamLock, old);
        return STATUS_DEVICE_NOT_READY;
    }
    driver = clockDispatch(pin);
    if (state) *state = pin->ClockState;
    if (driver && driver->CorrelatedTime) {
        if (!pin->ClockCalls++) KeResetEvent(&pin->ClockIdle);
        KeReleaseSpinLock(&pin->StreamLock, old);
        time->Time = driver->CorrelatedTime(&pin->Public.Pin, &time->SystemTime);
        doneClockCall(pin);
    } else {
        now = tickTime();
        KeQuerySystemTime(&system);
        time->SystemTime = system.QuadPart;
        time->Time = physical ? now : pin->ClockBase;
        if (!physical && pin->ClockState == KSSTATE_RUN) time->Time += now - pin->ClockStart;
        KeReleaseSpinLock(&pin->StreamLock, old);
    }
    return STATUS_SUCCESS;
}

static NTSTATUS clockResolution(AVS_OBJECT *pin, PKSRESOLUTION resolution)
{
    const KSCLOCK_DISPATCH *driver;
    KIRQL old;
    KeAcquireSpinLock(&pin->StreamLock, &old);
    if (pin->ClockClosed) {
        KeReleaseSpinLock(&pin->StreamLock, old);
        return STATUS_DEVICE_NOT_READY;
    }
    driver = clockDispatch(pin);
    if (driver && driver->Resolution) {
        if (!pin->ClockCalls++) KeResetEvent(&pin->ClockIdle);
        KeReleaseSpinLock(&pin->StreamLock, old);
        driver->Resolution(&pin->Public.Pin, resolution);
        doneClockCall(pin);
    } else {
        resolution->Granularity = KeQueryTimeIncrement();
        resolution->Error = resolution->Granularity;
        KeReleaseSpinLock(&pin->StreamLock, old);
    }
    return STATUS_SUCCESS;
}

static NTSTATUS getState(AVS_OBJECT *pin, PKSSTATE state)
{
    KIRQL old;
    NTSTATUS status;
    KeAcquireSpinLock(&pin->StreamLock, &old);
    status = pin->ClockClosed ? STATUS_DEVICE_NOT_READY : STATUS_SUCCESS;
    *state = pin->ClockState;
    KeReleaseSpinLock(&pin->StreamLock, old);
    return status;
}

VOID WkAvsClockState(AVS_OBJECT *pin, KSSTATE state)
{
    LONGLONG now;
    KIRQL old;
    KeAcquireSpinLock(&pin->StreamLock, &old);
    now = tickTime();
    if (pin->ClockState == KSSTATE_RUN) pin->ClockBase += now - pin->ClockStart;
    if (state == KSSTATE_RUN) pin->ClockStart = now;
    if (state == KSSTATE_STOP) {
        pin->ClockBase = 0;
        pin->StreamDiscontinuity = TRUE;
    }
    pin->ClockState = state;
    if (pin->Public.Pin.ResetState == KSRESET_BEGIN) pin->StreamDiscontinuity = TRUE;
    KeReleaseSpinLock(&pin->StreamLock, old);
}

static AVS_OBJECT *selectedClock(AVS_OBJECT *pin)
{
    AVS_OBJECT *source = NULL;
    KIRQL old;
    KeAcquireSpinLock(&pin->StreamLock, &old);
    if (!pin->ClockClosed) {
        source = pin->MasterClock;
        if (!source && (pin->ClockSelected || (pin->Public.Pin.Descriptor->Flags & KSPIN_FLAG_IMPLEMENT_CLOCK)))
            source = pin;
        if (source) WkAvsReference(source);
    }
    KeReleaseSpinLock(&pin->StreamLock, old);
    return source;
}

NTSTATUS WkAvsMasterClock(AVS_REQUEST *request, BOOLEAN get)
{
    AVS_OBJECT *pin = request->Object, *source = NULL, *previous;
    HANDLE handle;
    PFILE_OBJECT file = NULL, oldFile;
    KIRQL old;
    NTSTATUS status;
    if (get) {
        handle = NULL;
        return WkAvsCopyResult(request->Inner, request->Output, &handle, sizeof(handle));
    }
    if (request->OutLength < sizeof(handle)) return STATUS_BUFFER_TOO_SMALL;
    handle = *(HANDLE *)request->Output;
    if (handle) {
        AVS_OBJECT *clock;
        status = ObReferenceObjectByHandle(handle, FILE_READ_DATA, AVS_TYPE_IMPORT(IoFileObjectType),
                                           request->Outer->RequestorMode, (PVOID *)&file, NULL);
        if (!NT_SUCCESS(status)) return status;
        clock = WkAvsFromFile(file);
        if (clock && clock->Type == AvsClock && !clock->Cleaning) {
            source = clock->Parent;
            if (source != pin) WkAvsReference(source);
        }
        if (!source) {
            ObDereferenceObject(file);
            return STATUS_NOT_SUPPORTED;
        }
    }
    KeAcquireSpinLock(&pin->StreamLock, &old);
    if (pin->ClockClosed) {
        KeReleaseSpinLock(&pin->StreamLock, old);
        if (source && source != pin) WkAvsDereference(source);
        if (file) ObDereferenceObject(file);
        return STATUS_DELETE_PENDING;
    }
    previous = pin->MasterClock;
    oldFile = pin->MasterClockFile;
    pin->MasterClock = source == pin ? NULL : source;
    pin->MasterClockFile = file;
    pin->ClockSelected = source != NULL;
    pin->StreamDiscontinuity = TRUE;
    KeReleaseSpinLock(&pin->StreamLock, old);
    if (previous) WkAvsDereference(previous);
    if (oldFile) ObDereferenceObject(oldFile);
    return STATUS_SUCCESS;
}

static ULONG NTAPI clockAddRef(PIKSREFERENCECLOCK self)
{
    AVS_CLOCK *clock = CONTAINING_RECORD(self, AVS_CLOCK, Interface);
    return (ULONG)WkAvsAdjustRef(&clock->Lock, &clock->Refs, 1);
}

static VOID NTAPI releaseClock(PVOID context)
{
    AVS_CLOCK *clock = context;
    AVS_TRACE(("host: AVStream release reference clock %p pin %p\n", clock, clock->Pin));
    WkAvsDereference(clock->Pin);
    WkAvsFree(clock);
    AVS_TRACE(("host: AVStream reference clock released\n"));
}

static ULONG NTAPI clockRelease(PIKSREFERENCECLOCK self)
{
    AVS_CLOCK *clock = CONTAINING_RECORD(self, AVS_CLOCK, Interface);
    LONG refs = WkAvsAdjustRef(&clock->Lock, &clock->Refs, -1);
    if (!refs) {
        if (KeGetCurrentIrql() == PASSIVE_LEVEL) releaseClock(clock);
        else ExQueueWorkItem(&clock->ReleaseWork, DelayedWorkQueue);
    }
    return (ULONG)refs;
}

static NTSTATUS NTAPI clockQuery(PIKSREFERENCECLOCK self, const GUID *const id, PVOID *out)
{
    if (!out) return STATUS_INVALID_PARAMETER;
    *out = NULL;
    if (!WkAvsGuid(id, &unknownId)) return STATUS_NOINTERFACE;
    clockAddRef(self);
    *out = self;
    return STATUS_SUCCESS;
}

static LONGLONG timeFromClock(PIKSREFERENCECLOCK self, PLONGLONG system, BOOLEAN physical)
{
    AVS_CLOCK *clock = CONTAINING_RECORD(self, AVS_CLOCK, Interface);
    KSCORRELATED_TIME time;
    RtlZeroMemory(&time, sizeof(time));
    clockReading(clock->Pin, physical, &time, NULL);
    if (system) *system = time.SystemTime;
    return time.Time;
}

static LONGLONG NTAPI getTime(PIKSREFERENCECLOCK self) { return timeFromClock(self, NULL, FALSE); }
static LONGLONG NTAPI getPhysical(PIKSREFERENCECLOCK self) { return timeFromClock(self, NULL, TRUE); }
static LONGLONG NTAPI getCorrelated(PIKSREFERENCECLOCK self, PLONGLONG time) { return timeFromClock(self, time, FALSE); }
static LONGLONG NTAPI getCorrelatedPhysical(PIKSREFERENCECLOCK self, PLONGLONG time) { return timeFromClock(self, time, TRUE); }

static NTSTATUS NTAPI getResolution(PIKSREFERENCECLOCK self, PKSRESOLUTION resolution)
{
    AVS_CLOCK *clock = CONTAINING_RECORD(self, AVS_CLOCK, Interface);
    return resolution ? clockResolution(clock->Pin, resolution) : STATUS_INVALID_PARAMETER;
}

static NTSTATUS NTAPI getClockState(PIKSREFERENCECLOCK self, PKSSTATE state)
{
    AVS_CLOCK *clock = CONTAINING_RECORD(self, AVS_CLOCK, Interface);
    return state ? getState(clock->Pin, state) : STATUS_INVALID_PARAMETER;
}

static const IKsReferenceClockVtbl clockVtbl = {
    clockQuery, clockAddRef, clockRelease, getTime, getPhysical, getCorrelated, getCorrelatedPhysical,
    getResolution, getClockState
};

NTSTATUS NTAPI KsPinGetReferenceClockInterface(PKSPIN publicPin, PIKSREFERENCECLOCK *interface)
{
    AVS_OBJECT *pin = WkAvsObject(publicPin), *source;
    AVS_CLOCK *clock;
    KSSTATE state;
    if (!interface) return STATUS_INVALID_PARAMETER;
    *interface = NULL;
    if (!pin || pin->Type != AvsPin) return STATUS_INVALID_PARAMETER;
    source = selectedClock(pin);
    if (!source) return STATUS_DEVICE_NOT_READY;
    if (!NT_SUCCESS(getState(source, &state))) {
        WkAvsDereference(source);
        return STATUS_DEVICE_NOT_READY;
    }
    clock = WkAvsAlloc(sizeof(*clock));
    if (!clock) { WkAvsDereference(source); return STATUS_INSUFFICIENT_RESOURCES; }
    clock->Interface.lpVtbl = &clockVtbl;
    clock->Pin = source;
    clock->Refs = 1;
    KeInitializeSpinLock(&clock->Lock);
    ExInitializeWorkItem(&clock->ReleaseWork, releaseClock, clock);
    *interface = &clock->Interface;
    return STATUS_SUCCESS;
}

VOID WkAvsStampFrame(AVS_OBJECT *pin, PKSSTREAM_HEADER header)
{
    KSCORRELATED_TIME time;
    KSSTATE state;
    AVS_OBJECT *source;
    KIRQL old;
    KeAcquireSpinLock(&pin->StreamLock, &old);
    if (pin->StreamDiscontinuity) {
        header->OptionsFlags |= KSSTREAM_HEADER_OPTIONSF_DATADISCONTINUITY;
        pin->StreamDiscontinuity = FALSE;
    }
    state = pin->ClockState;
    KeReleaseSpinLock(&pin->StreamLock, old);
    if (state != KSSTATE_RUN || (header->OptionsFlags & KSSTREAM_HEADER_OPTIONSF_TIMEVALID)) return;
    source = selectedClock(pin);
    if (!source) return;
    if (NT_SUCCESS(clockReading(source, FALSE, &time, &state)) && state == KSSTATE_RUN) {
        header->PresentationTime.Time = time.Time;
        header->PresentationTime.Numerator = header->PresentationTime.Denominator = 1;
        header->OptionsFlags |= KSSTREAM_HEADER_OPTIONSF_TIMEVALID;
    }
    WkAvsDereference(source);
}

static LONGLONG FASTCALL fileTime(PFILE_OBJECT file)
{
    KSCORRELATED_TIME time;
    AVS_OBJECT *clock = WkAvsFromFile(file);
    return clock && clock->Type == AvsClock && NT_SUCCESS(clockReading(clock->Parent, FALSE, &time, NULL)) ?
           time.Time : 0;
}

static LONGLONG FASTCALL filePhysical(PFILE_OBJECT file)
{
    KSCORRELATED_TIME time;
    AVS_OBJECT *clock = WkAvsFromFile(file);
    return clock && clock->Type == AvsClock && NT_SUCCESS(clockReading(clock->Parent, TRUE, &time, NULL)) ?
           time.Time : 0;
}

static LONGLONG fileCorrelate(PFILE_OBJECT file, PLONGLONG system, BOOLEAN physical)
{
    KSCORRELATED_TIME time;
    AVS_OBJECT *clock = WkAvsFromFile(file);
    RtlZeroMemory(&time, sizeof(time));
    if (clock && clock->Type == AvsClock) clockReading(clock->Parent, physical, &time, NULL);
    if (system) *system = time.SystemTime;
    return time.Time;
}

static LONGLONG FASTCALL fileCorrelated(PFILE_OBJECT file, PLONGLONG system)
{ return fileCorrelate(file, system, FALSE); }
static LONGLONG FASTCALL fileCorrelatedPhysical(PFILE_OBJECT file, PLONGLONG system)
{ return fileCorrelate(file, system, TRUE); }

static const KSCLOCK_FUNCTIONTABLE clockFunctions = {
    fileTime, filePhysical, fileCorrelated, fileCorrelatedPhysical
};

NTSTATUS WkAvsClockProperty(AVS_REQUEST *request, ULONG id)
{
    AVS_OBJECT *pin = request->Object->Parent;
    KSCORRELATED_TIME time;
    KSRESOLUTION resolution;
    KSSTATE state;
    NTSTATUS status;
    PIRP irp = request->Inner;
    PVOID out = request->Output;
    switch (id) {
    case KSPROPERTY_CLOCK_TIME:
    case KSPROPERTY_CLOCK_PHYSICALTIME:
    case KSPROPERTY_CLOCK_CORRELATEDTIME:
    case KSPROPERTY_CLOCK_CORRELATEDPHYSICALTIME:
        status = clockReading(pin, (BOOLEAN)(id == KSPROPERTY_CLOCK_PHYSICALTIME ||
                              id == KSPROPERTY_CLOCK_CORRELATEDPHYSICALTIME), &time, NULL);
        if (!NT_SUCCESS(status)) return status;
        return id >= KSPROPERTY_CLOCK_CORRELATEDTIME ? WkAvsCopyResult(irp, out, &time, sizeof(time)) :
                                                       WkAvsCopyResult(irp, out, &time.Time, sizeof(time.Time));
    case KSPROPERTY_CLOCK_STATE:
        status = getState(pin, &state);
        if (!NT_SUCCESS(status)) return status;
        return WkAvsCopyResult(irp, out, &state, sizeof(state));
    case KSPROPERTY_CLOCK_RESOLUTION:
        status = clockResolution(pin, &resolution);
        if (!NT_SUCCESS(status)) return status;
        return WkAvsCopyResult(irp, out, &resolution, sizeof(resolution));
    case KSPROPERTY_CLOCK_FUNCTIONTABLE:
        if (request->Outer->RequestorMode != KernelMode) return STATUS_ACCESS_DENIED;
        return WkAvsCopyResult(irp, out, &clockFunctions, sizeof(clockFunctions));
    }
    return STATUS_NOT_FOUND;
}

/* Clock notifications are sampled with the actual host tick. The callback
 * rechecks presentation time, so a pause cannot deliver a future mark. */
static BOOLEAN NTAPI dueMark(PVOID context, PKSEVENT_ENTRY entry)
{
    LONGLONG now = *(PLONGLONG)context;
    if (entry->EventItem->EventId == KSEVENT_CLOCK_POSITION_MARK) {
        PKSEVENT_TIME_MARK mark = (PKSEVENT_TIME_MARK)entry->EventData;
        if (mark->MarkTime < 0 || now < mark->MarkTime) return FALSE;
        mark->MarkTime = -1;
    } else {
        PKSEVENT_TIME_INTERVAL interval = (PKSEVENT_TIME_INTERVAL)entry->EventData;
        LONGLONG delta, length = interval->Interval;
        LARGE_INTEGER step;
        if (interval->TimeBase < 0 || now < interval->TimeBase) return FALSE;
        /* Coalesce missed marks while keeping the interval's original
         * phase. Compute the remainder without a 64-bit CRT divide. */
        delta = now - interval->TimeBase;
        step.QuadPart = length;
        while (step.QuadPart <= delta - step.QuadPart) step = RtlExtendedIntegerMultiply(step, 2);
        while (step.QuadPart >= length) {
            if (delta >= step.QuadPart) delta -= step.QuadPart;
            step.u.LowPart = (step.u.LowPart >> 1) | ((ULONG)step.u.HighPart << 31);
            step.u.HighPart >>= 1;
        }
        delta = length - delta;
        if (delta > (LONGLONG)(~(ULONGLONG)0 >> 1) - now) interval->TimeBase = -1;
        else interval->TimeBase = now + delta;
    }
    return TRUE;
}

static VOID endPoll(AVS_OBJECT *clock)
{
    clock->ClockPolling = FALSE;
    KeSetEvent(&clock->ClockIdle, IO_NO_INCREMENT, FALSE);
}

static BOOLEAN beginArm(AVS_OBJECT *clock)
{
    if (clock->ClockArming) {
        clock->ClockRearm = TRUE;
        return FALSE;
    }
    clock->ClockArming = TRUE;
    KeResetEvent(&clock->ClockArmIdle);
    return TRUE;
}

static VOID armClock(AVS_OBJECT *clock)
{
    const KSCLOCK_DISPATCH *driver = clockDispatch(clock->Parent);
    LARGE_INTEGER due;
    KIRQL old;
    due.QuadPart = -(LONGLONG)KeQueryTimeIncrement();
    for (;;) {
        if (driver && driver->SetTimer)
            driver->SetTimer(&clock->Parent->Public.Pin, &clock->ClockTimer, due, &clock->ClockDpc);
        else KeSetTimer(&clock->ClockTimer, due, &clock->ClockDpc);
        KeAcquireSpinLock(&clock->StreamLock, &old);
        if (clock->ClockRearm && !clock->ClockClosed) {
            clock->ClockRearm = FALSE;
            KeReleaseSpinLock(&clock->StreamLock, old);
            continue;
        }
        if (clock->ClockRearm) endPoll(clock);
        clock->ClockArming = clock->ClockRearm = FALSE;
        KeSetEvent(&clock->ClockArmIdle, IO_NO_INCREMENT, FALSE);
        KeReleaseSpinLock(&clock->StreamLock, old);
        return;
    }
}

static VOID NTAPI clockDpc(PKDPC dpc, PVOID context, PVOID a, PVOID b)
{
    AVS_OBJECT *clock = context;
    KSCORRELATED_TIME time;
    KSSTATE state;
    KIRQL old, events;
    BOOLEAN arm = FALSE;
    (void)dpc;
    (void)a;
    (void)b;
    if (NT_SUCCESS(clockReading(clock->Parent, FALSE, &time, &state)) && state == KSSTATE_RUN) {
        KsGenerateEvents(clock, &clockEvents, KSEVENT_CLOCK_POSITION_MARK, 0, NULL, dueMark, &time.Time);
        KsGenerateEvents(clock, &clockEvents, KSEVENT_CLOCK_INTERVAL_MARK, 0, NULL, dueMark, &time.Time);
    }
    KeAcquireSpinLock(&clock->StreamLock, &old);
    KeAcquireSpinLock(&clock->EventLock, &events);
    if (!clock->ClockClosed && !IsListEmpty(&clock->Events)) arm = beginArm(clock);
    else endPoll(clock);
    KeReleaseSpinLock(&clock->EventLock, events);
    KeReleaseSpinLock(&clock->StreamLock, old);
    if (arm) armClock(clock);
}

VOID WkAvsInitClock(AVS_OBJECT *object)
{
    KeInitializeEvent(&object->ClockIdle, NotificationEvent, TRUE);
    if (object->Type == AvsClock) {
        KeInitializeEvent(&object->ClockArmIdle, NotificationEvent, TRUE);
        KeInitializeTimer(&object->ClockTimer);
        KeInitializeDpc(&object->ClockDpc, clockDpc, object);
    }
}

VOID WkAvsClockSchedule(AVS_OBJECT *clock)
{
    KIRQL old;
    BOOLEAN arm = FALSE;
    KeAcquireSpinLock(&clock->StreamLock, &old);
    if (!clock->ClockClosed && !clock->ClockPolling) {
        clock->ClockPolling = TRUE;
        KeResetEvent(&clock->ClockIdle);
        arm = beginArm(clock);
    }
    KeReleaseSpinLock(&clock->StreamLock, old);
    if (arm) armClock(clock);
}

VOID WkAvsCloseClock(AVS_OBJECT *object)
{
    AVS_OBJECT *source;
    PFILE_OBJECT file;
    KIRQL old;
    BOOLEAN stopPoll;
    if (object->Type != AvsClock && object->Type != AvsPin) return;
    AVS_TRACE(("host: AVStream close clock object %p\n", object));
    KeAcquireSpinLock(&object->StreamLock, &old);
    stopPoll = object->Type == AvsClock && !object->ClockClosed && object->ClockPolling;
    object->ClockClosed = TRUE;
    source = object->MasterClock;
    object->MasterClock = NULL;
    file = object->MasterClockFile;
    object->MasterClockFile = NULL;
    KeReleaseSpinLock(&object->StreamLock, old);
    if (object->Type == AvsClock) {
        AVS_TRACE(("host: AVStream close clock object %p waiting for timer arm\n", object));
        KeWaitForSingleObject(&object->ClockArmIdle, Executive, KernelMode, FALSE, NULL);
    }
    if (stopPoll) {
        const KSCLOCK_DISPATCH *driver = clockDispatch(object->Parent);
        BOOLEAN cancelled;
        /* Closing stops rearming. Wait for a SetTimer already admitted
         * before trying to take the timer back. A fired timer's DPC is left
         * to run: on the NT 5 kernels KeRemoveQueueDpc answers TRUE also for
         * a DPC another processor has just dequeued and is about to run. The
         * DPC sees ClockClosed and ends the poll itself. */
        AVS_TRACE(("host: AVStream close clock CancelTimer %p pin %p timer %p\n",
                   driver ? (PVOID)driver->CancelTimer : NULL,
                   &object->Parent->Public.Pin, &object->ClockTimer));
        cancelled = driver && driver->CancelTimer ?
            driver->CancelTimer(&object->Parent->Public.Pin, &object->ClockTimer) :
            KeCancelTimer(&object->ClockTimer);
        AVS_TRACE(("host: AVStream close clock CancelTimer returned %u\n", (ULONG)cancelled));
        if (cancelled) {
            KeAcquireSpinLock(&object->StreamLock, &old);
            endPoll(object);
            KeReleaseSpinLock(&object->StreamLock, old);
        }
    }
    AVS_TRACE(("host: AVStream close clock object %p waiting for idle\n", object));
    KeWaitForSingleObject(&object->ClockIdle, Executive, KernelMode, FALSE, NULL);
    /* The timer DPC can signal idle before it lets go of StreamLock. */
    KeAcquireSpinLock(&object->StreamLock, &old);
    KeReleaseSpinLock(&object->StreamLock, old);
    if (source) {
        AVS_TRACE(("host: AVStream release clock source %p\n", source));
        WkAvsDereference(source);
        AVS_TRACE(("host: AVStream clock source released\n"));
    }
    if (file) {
        AVS_TRACE(("host: AVStream release clock file %p\n", file));
        ObDereferenceObject(file);
        AVS_TRACE(("host: AVStream clock file released\n"));
    }
    AVS_TRACE(("host: AVStream close clock returned object %p\n", object));
}

static NTSTATUS NTAPI addClockEvent(PIRP irp, PKSEVENTDATA data, PKSEVENT_ENTRY entry)
{
    if (entry->EventItem->EventId == KSEVENT_CLOCK_POSITION_MARK) {
        if (((PKSEVENT_TIME_MARK)data)->MarkTime < 0) return STATUS_INVALID_PARAMETER;
    } else {
        PKSEVENT_TIME_INTERVAL interval = (PKSEVENT_TIME_INTERVAL)data;
        if (interval->TimeBase < 0 || interval->Interval <= 0) return STATUS_INVALID_PARAMETER;
    }
    return KsDefaultAddEventHandler(irp, data, entry);
}

static const KSEVENT_ITEM clockItems[] = {
    { KSEVENT_CLOCK_INTERVAL_MARK, sizeof(KSEVENT_TIME_INTERVAL), 0, addClockEvent, NULL, NULL },
    { KSEVENT_CLOCK_POSITION_MARK, sizeof(KSEVENT_TIME_MARK), 0, addClockEvent, NULL, NULL }
};
static const KSEVENT_SET clockEventSet = { &clockEvents, 2, clockItems };

NTSTATUS WkAvsClockEvent(AVS_REQUEST *request, PKSIDENTIFIER id)
{
    if (!WkAvsGuid(&id->Set, &clockEvents) || id->Id > KSEVENT_CLOCK_POSITION_MARK) return STATUS_NOT_FOUND;
    return WkAvsEventControl(request, IOCTL_KS_ENABLE_EVENT, id, &clockEventSet, &clockItems[id->Id]);
}
