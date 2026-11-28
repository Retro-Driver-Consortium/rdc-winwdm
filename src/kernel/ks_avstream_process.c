/* AVStream processing gates and callback scheduling (record 0050).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "ks_avstream_private.h"
#include "wkcc.h"

#define AVS_PROCESS_PINS 64
#define AVS_PROCESS_PASSES 64

typedef struct {
    KSPROCESSPIN Public;
    AVS_OBJECT *Pin;
    PKSSTREAM_POINTER Held;
    ULONG Generation, Capacity;
    BOOLEAN GateCaptured;
} AVS_PROCESS_PIN;

typedef struct {
    KSPROCESSPIN_INDEXENTRY Index[AVS_PROCESS_PINS];
    AVS_PROCESS_PIN Entries[AVS_PROCESS_PINS];
    PKSPROCESSPIN Pins[AVS_PROCESS_PINS];
    ULONG Count;
} AVS_PROCESS_INDEX;

static PFNKSFILTERPROCESS filterProcess(AVS_OBJECT *object)
{
    const KSFILTER_DISPATCH *dispatch = object->Filter->Public.Filter.Descriptor->Dispatch;
    return dispatch ? dispatch->Process : NULL;
}

static AVS_OBJECT *processingOwner(AVS_OBJECT *pin)
{
    return pin->Type == AvsPin && filterProcess(pin) ? pin->Filter : pin;
}

static ULONG generation(AVS_OBJECT *pin)
{
    ULONG value;
    KIRQL old;
    KeAcquireSpinLock(&pin->StreamLock, &old);
    value = pin->StreamProgress;
    KeReleaseSpinLock(&pin->StreamLock, old);
    return value;
}

static BOOLEAN eligibleState(AVS_OBJECT *pin)
{
    PKSPIN pub = &pin->Public.Pin;
    ULONG flags = pub->Descriptor->Flags;
    KSSTATE minimum = flags & KSPIN_FLAG_PROCESS_IN_RUN_STATE_ONLY ? KSSTATE_RUN : KSSTATE_PAUSE;
    return pub->DeviceState >= minimum && pub->ResetState != KSRESET_BEGIN &&
           pin->Created && !pin->Cleaning;
}

/* Capturing the AND threshold temporarily closes the gate and propagates
 * that transition to any gate the minidriver chained to it. */
static VOID gateInput(PKSGATE gate, LONG delta)
{
    LONG threshold = delta > 0 ? 1 : 0;
    for (; gate; gate = gate->NextGate)
        if (WK_ADD_FETCH(&gate->Count, delta) != threshold) break;
}

static BOOLEAN captureGate(AVS_OBJECT *pin)
{
    if (WK_CMPXCHG(&pin->Gate.Count, 0, 1) != 1) return FALSE;
    gateInput(pin->Gate.NextGate, -1);
    return TRUE;
}

PKSGATE NTAPI KsPinGetAndGate(PKSPIN publicPin)
{
    AVS_OBJECT *pin = WkAvsObject(publicPin);
    return pin && pin->Type == AvsPin ? &pin->Gate : NULL;
}

static VOID processingMutex(PVOID publicObject, AVS_TYPE type, BOOLEAN acquire)
{
    AVS_OBJECT *object = WkAvsObject(publicObject);
    if (!object || object->Type != type) return;
    object = processingOwner(object);
    if (acquire) WkAvsLock(&object->Processing);
    else WkAvsUnlock(&object->Processing);
}

VOID NTAPI KsPinAcquireProcessingMutex(PKSPIN pin) { processingMutex(pin, AvsPin, TRUE); }
VOID NTAPI KsPinReleaseProcessingMutex(PKSPIN pin) { processingMutex(pin, AvsPin, FALSE); }
VOID NTAPI KsFilterAcquireProcessingMutex(PKSFILTER filter) { processingMutex(filter, AvsFilter, TRUE); }
VOID NTAPI KsFilterReleaseProcessingMutex(PKSFILTER filter) { processingMutex(filter, AvsFilter, FALSE); }

/* The caller holds filter control, so no new pass can enter while the
 * current pass drains. Release processing before calling the minidriver. */
VOID WkAvsDrainProcessing(AVS_OBJECT *pin)
{
    AVS_OBJECT *owner = processingOwner(pin);
    WkAvsLock(&owner->Processing);
    WkAvsUnlock(&owner->Processing);
}

static VOID hold(AVS_OBJECT *pin)
{
    WkAvsReference(pin);
    if (!pin->Active++) KeResetEvent(&pin->Idle);
}

static VOID drop(AVS_OBJECT *pin)
{
    WkAvsLock(&pin->Filter->Control);
    if (!--pin->Active) {
        KeSetEvent(&pin->Idle, IO_NO_INCREMENT, FALSE);
        WkAvsScheduleClose(pin);
    }
    WkAvsUnlock(&pin->Filter->Control);
    WkAvsDereference(pin);
}

static BOOLEAN activate(AVS_PROCESS_PIN *entry)
{
    KSPROCESSPIN *p = &entry->Public;
    PKSSTREAM_POINTER stream = KsPinGetLeadingEdgeStreamPointer(p->Pin, KSSTREAM_POINTER_STATE_LOCKED);
    entry->Held = p->StreamPointer = stream;
    p->Data = stream ? stream->Offset->Data : NULL;
    entry->Capacity = p->BytesAvailable = stream ? stream->Offset->Remaining : 0;
    p->BytesUsed = 0;
    p->Terminate = FALSE;
    p->Flags = stream && p->Pin->DataFlow == KSPIN_DATAFLOW_IN ? stream->StreamHeader->OptionsFlags : 0;
    return stream != NULL;
}

static BOOLEAN validProcessPin(AVS_PROCESS_PIN *entry)
{
    KSPROCESSPIN *p = &entry->Public;
    return p->Pin == &entry->Pin->Public.Pin && p->StreamPointer == entry->Held &&
           p->Terminate <= TRUE &&
           (entry->Held ? p->BytesUsed <= entry->Capacity : !p->BytesUsed && !p->Terminate);
}

static VOID releaseProcessPin(AVS_PROCESS_PIN *entry, BOOLEAN commit)
{
    KSPROCESSPIN *p = &entry->Public;
    if (!entry->Held) return;
    if (commit && (p->BytesUsed || p->Terminate)) {
        BOOLEAN input = entry->Pin->Public.Pin.DataFlow == KSPIN_DATAFLOW_IN;
        KsStreamPointerAdvanceOffsetsAndUnlock(entry->Held, input ? p->BytesUsed : 0,
                                                input ? 0 : p->BytesUsed, p->Terminate);
    } else KsStreamPointerUnlock(entry->Held, FALSE);
    entry->Held = NULL;
}

BOOLEAN NTAPI KsProcessPinUpdate(PKSPROCESSPIN processPin)
{
    AVS_PROCESS_PIN *entry = (AVS_PROCESS_PIN *)processPin;
    if (!entry || !eligibleState(entry->Pin) || !validProcessPin(entry)) return FALSE;
    releaseProcessPin(entry, TRUE);
    return activate(entry) || (entry->Pin->Public.Pin.Descriptor->Flags & KSPIN_FLAG_FRAMES_NOT_REQUIRED_FOR_PROCESSING);
}

/* Build the index in factory order and hold each admitted pin through the
 * dispatch. Pending creates and stopped optional instances are skipped. */
static BOOLEAN buildIndex(AVS_OBJECT *filter, AVS_PROCESS_INDEX *snapshot)
{
    ULONG id, count = filter->Public.Filter.Descriptor->PinDescriptorsCount;
    BOOLEAN anyRunRequired = FALSE, anyRun = FALSE;
    if (!count || count > AVS_PROCESS_PINS) return FALSE;
    for (id = 0; id < count; ++id) {
        const KSPIN_DESCRIPTOR_EX *desc = WkAvsPinDescriptor(filter, id);
        ULONG first = snapshot->Count, frames = 0, flags;
        PLIST_ENTRY link;
        if (!desc) return FALSE;
        flags = desc->Flags;
        snapshot->Index[id].Pins = snapshot->Pins + first;
        for (link = filter->Children.Flink; link != &filter->Children; link = link->Flink) {
            AVS_OBJECT *pin = CONTAINING_RECORD(link, AVS_OBJECT, Link);
            AVS_PROCESS_PIN *entry;
            ULONG pinFlags;
            if (pin->Type != AvsPin || pin->Public.Pin.Id != id || !pin->File || pin->Cleaning) continue;
            pinFlags = pin->Public.Pin.Descriptor->Flags;
            if (pinFlags & KSPIN_FLAG_PROCESS_IF_ANY_IN_RUN_STATE) {
                anyRunRequired = TRUE;
                if (pin->Public.Pin.DeviceState == KSSTATE_RUN) anyRun = TRUE;
            }
            if (!eligibleState(pin)) {
                if (pin->Public.Pin.DeviceState != KSSTATE_STOP ||
                    (pinFlags & KSPIN_FLAG_PROCESS_IN_RUN_STATE_ONLY)) return FALSE;
                continue;
            }
            if (snapshot->Count == AVS_PROCESS_PINS) return FALSE;
            entry = &snapshot->Entries[snapshot->Count];
            snapshot->Pins[snapshot->Count++] = &entry->Public;
            hold(pin);
            entry->Pin = pin;
            entry->Public.Pin = &pin->Public.Pin;
            entry->GateCaptured = captureGate(pin);
            if (!entry->GateCaptured) return FALSE;
            entry->Generation = generation(pin);
            if (activate(entry)) ++frames;
            else if (!(pinFlags & (KSPIN_FLAG_FRAMES_NOT_REQUIRED_FOR_PROCESSING |
                                   KSPIN_FLAG_SOME_FRAMES_REQUIRED_FOR_PROCESSING))) return FALSE;
        }
        snapshot->Index[id].Count = snapshot->Count - first;
        if (snapshot->Index[id].Count < desc->InstancesNecessary ||
            ((flags & KSPIN_FLAG_SOME_FRAMES_REQUIRED_FOR_PROCESSING) &&
             snapshot->Index[id].Count && !frames)) return FALSE;
    }
    return snapshot->Count && (!anyRunRequired || anyRun);
}

static BOOLEAN runFilter(AVS_OBJECT *filter, PFNKSFILTERPROCESS process)
{
    AVS_PROCESS_INDEX *snapshot = WkAvsAlloc(sizeof(*snapshot));
    BOOLEAN ready, progress = FALSE, commit = FALSE;
    ULONG i;
    if (!snapshot) return FALSE;
    WkAvsLock(&filter->Control);
    WkAvsLock(&filter->Processing);
    ready = !filter->Cleaning &&
            buildIndex(filter, snapshot);
    WkAvsUnlock(&filter->Control);
    if (ready) {
        NTSTATUS status;
        KIRQL old = PASSIVE_LEVEL;
        BOOLEAN dispatch = !!(filter->Public.Filter.Descriptor->Flags & KSFILTER_FLAG_DISPATCH_LEVEL_PROCESSING);
        if (dispatch) KeRaiseIrql(DISPATCH_LEVEL, &old);
        status = process(&filter->Public.Filter, snapshot->Index);
        if (dispatch) KeLowerIrql(old);
        commit = NT_SUCCESS(status) && status != STATUS_PENDING;
        for (i = 0; commit && i < snapshot->Count; ++i)
            commit = validProcessPin(&snapshot->Entries[i]);
    }
    for (i = 0; i < snapshot->Count; ++i) {
        AVS_PROCESS_PIN *entry = &snapshot->Entries[i];
        releaseProcessPin(entry, commit);
        if (entry->GateCaptured) gateInput(&entry->Pin->Gate, 1);
        if (generation(entry->Pin) != entry->Generation) progress = TRUE;
    }
    WkAvsUnlock(&filter->Processing);
    for (i = 0; i < snapshot->Count; ++i) drop(snapshot->Entries[i].Pin);
    WkAvsFree(snapshot);
    return progress;
}

static BOOLEAN runPin(AVS_OBJECT *pin)
{
    PKSPIN publicPin = &pin->Public.Pin;
    const KSPIN_DISPATCH *dispatch;
    ULONG before, flags;
    BOOLEAN ready;
    NTSTATUS status;
    KIRQL old = PASSIVE_LEVEL;
#ifdef WK_AVSTREAM_TRACE
    static volatile LONG tracePasses;
    BOOLEAN trace = WK_ADD_FETCH(&tracePasses, 1) <= 128;
#endif
    WkAvsLock(&pin->Filter->Control);
    WkAvsLock(&pin->Processing);
    dispatch = publicPin->Descriptor->Dispatch;
    flags = publicPin->Descriptor->Flags;
    ready = dispatch && dispatch->Process && eligibleState(pin) && WkAvsHasFrames(pin) && captureGate(pin);
#ifdef WK_AVSTREAM_TRACE
    if (trace) AVS_TRACE(("host: AVStream process pin %p state %u flags %08x ready %u\n",
                          pin, (ULONG)publicPin->DeviceState, flags, (ULONG)ready));
#endif
    if (ready) hold(pin);
    WkAvsUnlock(&pin->Filter->Control);
    if (!ready) {
        WkAvsUnlock(&pin->Processing);
        return FALSE;
    }
    before = generation(pin);
    if (flags & KSPIN_FLAG_DISPATCH_LEVEL_PROCESSING) KeRaiseIrql(DISPATCH_LEVEL, &old);
    status = dispatch->Process(publicPin);
    if (flags & KSPIN_FLAG_DISPATCH_LEVEL_PROCESSING) KeLowerIrql(old);
    gateInput(&pin->Gate, 1);
    ready = NT_SUCCESS(status) && (status != STATUS_PENDING || (flags & KSPIN_FLAG_ASYNCHRONOUS_PROCESSING)) &&
            generation(pin) != before;
#ifdef WK_AVSTREAM_TRACE
    if (trace) AVS_TRACE(("host: AVStream process pin %p status %08x progress %u\n",
                          pin, (ULONG)status, (ULONG)ready));
#endif
    WkAvsUnlock(&pin->Processing);
    drop(pin);
    return ready;
}

static WORK_QUEUE_TYPE workQueue(ULONG flags)
{
    if (flags & KSPIN_FLAG_HYPERCRITICAL_PROCESSING) return HyperCriticalWorkQueue;
    if (flags & KSPIN_FLAG_CRITICAL_PROCESSING) return CriticalWorkQueue;
    return DelayedWorkQueue;
}

static ULONG processFlags(AVS_OBJECT *object)
{
    return object->Type == AvsPin ? object->Public.Pin.Descriptor->Flags :
           object->Public.Filter.Descriptor->Flags;
}

static BOOLEAN runProcessing(AVS_OBJECT *object)
{
    AVS_OBJECT *device = object->Device;
    BOOLEAN admitted, progress;
    KIRQL old;
    KeAcquireSpinLock(&device->PowerLock, &old);
    admitted = device->ProcessingOpen;
    if (admitted && !device->ProcessingCalls++) KeResetEvent(&device->ProcessingIdle);
    KeReleaseSpinLock(&device->PowerLock, old);
    if (!admitted) return FALSE;
    progress = object->Type == AvsPin ? runPin(object) : runFilter(object, filterProcess(object));
    KeAcquireSpinLock(&device->PowerLock, &old);
    if (!--device->ProcessingCalls) KeSetEvent(&device->ProcessingIdle, IO_NO_INCREMENT, FALSE);
    KeReleaseSpinLock(&device->PowerLock, old);
    return progress;
}

static VOID NTAPI processWork(PVOID context)
{
    AVS_OBJECT *object = context;
    ULONG passes = 0;
    BOOLEAN progress, retried = FALSE, again;
    KIRQL old;
    for (;;) {
        KeAcquireSpinLock(&object->StreamLock, &old);
        object->ProcessAgain = FALSE;
        KeReleaseSpinLock(&object->StreamLock, old);
        progress = runProcessing(object);
        KeAcquireSpinLock(&object->StreamLock, &old);
        again = progress || (object->ProcessAgain && !retried);
        retried = !progress;
        if (!again) object->ProcessBusy = FALSE;
        KeReleaseSpinLock(&object->StreamLock, old);
        if (!again || ++passes == AVS_PROCESS_PASSES) break;
    }
    if (again) ExQueueWorkItem(&object->ProcessWork, workQueue(processFlags(object)));
    else WkAvsDereference(object);
}

static VOID attempt(AVS_OBJECT *object)
{
    KIRQL old;
    BOOLEAN start;
    KeAcquireSpinLock(&object->StreamLock, &old);
    start = !object->ProcessBusy;
    if (start) {
        object->ProcessBusy = TRUE;
        WkAvsReference(object);
        ExInitializeWorkItem(&object->ProcessWork, processWork, object);
    } else object->ProcessAgain = TRUE;
    KeReleaseSpinLock(&object->StreamLock, old);
    /* A caller may already hold control or processing, including in a
     * class callback. Queue the pass so it can acquire control first. */
    if (start) ExQueueWorkItem(&object->ProcessWork, workQueue(processFlags(object)));
}

VOID WkAvsTriggerPin(AVS_OBJECT *pin)
{
    ULONG flags = pin->Public.Pin.Descriptor->Flags;
    if (!(flags & KSPIN_FLAG_DO_NOT_INITIATE_PROCESSING))
        attempt(processingOwner(pin));
}

VOID NTAPI KsPinAttemptProcessing(PKSPIN publicPin, BOOLEAN async)
{
    AVS_OBJECT *pin = WkAvsObject(publicPin);
    (void)async;
    if (pin && pin->Type == AvsPin) attempt(processingOwner(pin));
}

VOID NTAPI KsFilterAttemptProcessing(PKSFILTER publicFilter, BOOLEAN async)
{
    AVS_OBJECT *filter = WkAvsObject(publicFilter);
    (void)async;
    if (filter && filter->Type == AvsFilter && filterProcess(filter)) attempt(filter);
}
