/* AVStream processing gates and callback scheduling (record 0050).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "ks_avstream_private.h"
#include "wkcc.h"

#ifdef WK_HOST
LONG WhInterlockedAdd(volatile LONG *value, LONG add);
LONG WhInterlockedCompareExchange(volatile LONG *value, LONG exchange, LONG compare);
#else
#define WhInterlockedAdd WK_ADD_FETCH
#define WhInterlockedCompareExchange WK_CMPXCHG
#endif

#define AVS_PROCESS_PINS 64
#define AVS_PROCESS_PASSES 64

typedef struct {
    KSPROCESSPIN Public;
    AVS_OBJECT *Pin;
    PKSSTREAM_POINTER Held;
    const KSPROCESSPIN_INDEXENTRY *Group;
    ULONG Capacity;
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
        if (WhInterlockedAdd(&gate->Count, delta) != threshold) break;
}

static BOOLEAN captureGate(AVS_OBJECT *pin)
{
    if (WhInterlockedCompareExchange(&pin->Gate.Count, 0, 1) != 1) return FALSE;
    gateInput(pin->Gate.NextGate, -1);
    return TRUE;
}

PKSGATE NTAPI KsPinGetAndGate(PKSPIN publicPin)
{
    AVS_OBJECT *pin = WkAvsObject(publicPin);
    return pin && pin->Type == AvsPin ? &pin->Gate : NULL;
}

static VOID attemptProcessing(AVS_OBJECT *object, BOOLEAN asynchronous);

/* XP SP3 ks.sys 0x1438e: release the processing mutex; when a try found it
 * busy meanwhile (flag 2), the releaser runs the processing again (inline,
 * or queued where the caller cannot have it run in its context). */
static VOID releaseProcessing(AVS_OBJECT *owner, BOOLEAN inline_)
{
    KIRQL old;
    BOOLEAN last = owner->Processing.Depth == 1, retry;
    WkAvsUnlock(&owner->Processing);
    if (!last) return;
    KeAcquireSpinLock(&owner->StreamLock, &old);
    retry = owner->ProcessRetry;
    owner->ProcessRetry = FALSE;
    KeReleaseSpinLock(&owner->StreamLock, old);
    if (retry) attemptProcessing(owner, (BOOLEAN)!inline_);
}

static VOID processingMutex(PVOID publicObject, AVS_TYPE type, BOOLEAN acquire)
{
    AVS_OBJECT *object = WkAvsObject(publicObject);
    if (!object || object->Type != type) return;
    object = processingOwner(object);
    if (acquire) WkAvsLock(&object->Processing);
    else releaseProcessing(object, TRUE);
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
    releaseProcessing(owner, FALSE);
}

static VOID hold(AVS_OBJECT *pin)
{
    WkAvsReference(pin);
    if (!pin->Active++) KeResetEvent(&pin->Idle);
}

static VOID dropHeld(AVS_OBJECT *pin)
{
    if (!--pin->Active) {
        KeSetEvent(&pin->Idle, IO_NO_INCREMENT, FALSE);
        WkAvsScheduleClose(pin);
    }
}

static VOID drop(AVS_OBJECT *pin)
{
    BOOLEAN control = WkAvsEnterControl(&pin->Filter->Control);
    dropHeld(pin);
    if (control) WkAvsUnlockControl(&pin->Filter->Control);
    WkAvsDereference(pin);
}

static VOID NTAPI dropWork(PVOID context)
{
    AVS_OBJECT *pin = context;
    KIRQL old;
    ULONG count;
    KeAcquireSpinLock(&pin->StreamLock, &old);
    count = pin->DropsDeferred;
    pin->DropsDeferred = 0;
    KeReleaseSpinLock(&pin->StreamLock, old);
    while (count--) drop(pin);
}

/* The end of a pass run where control cannot be waited for (raised IRQL, or
 * a caller holding processing): control is tried, and when busy the drop
 * goes to a work item. The pass's reference keeps the pin. */
static VOID dropFrom(AVS_OBJECT *pin, BOOLEAN tryLocks)
{
    KIRQL old;
    BOOLEAN queue;
    if (!tryLocks || (KeGetCurrentIrql() == PASSIVE_LEVEL &&
                      pin->Filter->Control.Owner == KeGetCurrentThread())) {
        drop(pin);
        return;
    }
    if (WkAvsTryLockControl(&pin->Filter->Control)) {
        dropHeld(pin);
        WkAvsUnlockControl(&pin->Filter->Control);
        WkAvsDereference(pin);
        return;
    }
    KeAcquireSpinLock(&pin->StreamLock, &old);
    queue = !pin->DropsDeferred++;
    KeReleaseSpinLock(&pin->StreamLock, old);
    if (queue) {
        ExInitializeWorkItem(&pin->DropWork, dropWork, pin);
        ExQueueWorkItem(&pin->DropWork, DelayedWorkQueue);
    }
}

/* The locks of one pass, control first as always. The work item waits for
 * both. A caller running the pass itself (tryLocks) may already hold a
 * processing mutex of this filter, so control, unless it is the caller's,
 * is only tried. Processing is waited for at PASSIVE_LEVEL (XP 0x14a51; the
 * caller's own hold is taken again) and tried above it; a busy one is noted
 * for its releaser (XP SP3 flag 2, set before the try so a release between
 * the try and the note is not missed). */
typedef enum { AvsLocked, AvsControlBusy, AvsProcessingBusy } AVS_LOCKS;

static AVS_LOCKS lockPass(AVS_OBJECT *owner, BOOLEAN tryLocks, BOOLEAN *control)
{
    KIRQL old;
    if (!tryLocks) {
        *control = WkAvsEnterControl(&owner->Filter->Control);
        WkAvsLock(&owner->Processing);
        return AvsLocked;
    }
    if (KeGetCurrentIrql() == PASSIVE_LEVEL && owner->Filter->Control.Owner == KeGetCurrentThread())
        *control = FALSE;
    else if (WkAvsTryLockControl(&owner->Filter->Control)) *control = TRUE;
    else return AvsControlBusy;
    if (KeGetCurrentIrql() == PASSIVE_LEVEL) {
        WkAvsLock(&owner->Processing);
        return AvsLocked;
    }
    KeAcquireSpinLock(&owner->StreamLock, &old);
    owner->ProcessRetry = TRUE;
    KeReleaseSpinLock(&owner->StreamLock, old);
    if (!WkAvsTryLock(&owner->Processing)) {
        if (*control) WkAvsUnlockControl(&owner->Filter->Control);
        return AvsProcessingBusy;
    }
    KeAcquireSpinLock(&owner->StreamLock, &old);
    owner->ProcessRetry = FALSE;
    KeReleaseSpinLock(&owner->StreamLock, old);
    return AvsLocked;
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
    ULONG flags, i;
    if (!entry || !entry->Pin || !eligibleState(entry->Pin) || !validProcessPin(entry)) return FALSE;
    releaseProcessPin(entry, TRUE);
    flags = entry->Pin->Public.Pin.Descriptor->Flags;
    if (activate(entry) || (flags & KSPIN_FLAG_FRAMES_NOT_REQUIRED_FOR_PROCESSING)) return TRUE;
    if (!(flags & KSPIN_FLAG_SOME_FRAMES_REQUIRED_FOR_PROCESSING)) return FALSE;
    for (i = 0; i < entry->Group->Count; ++i) {
        AVS_PROCESS_PIN *peer = (AVS_PROCESS_PIN *)entry->Group->Pins[i];
        /* The snapshot pins stay referenced during the callback. Use the
         * queue so a canceled frame does not make an empty pin ready. */
        if (peer != entry && eligibleState(peer->Pin) && WkAvsHasFrames(peer->Pin)) return TRUE;
    }
    return FALSE;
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
            entry->Group = &snapshot->Index[id];
            entry->Public.Pin = &pin->Public.Pin;
            entry->GateCaptured = captureGate(pin);
            if (!entry->GateCaptured) return FALSE;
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

/* One pass. Returns TRUE when the minidriver's Process returned success
 * (not STATUS_PENDING): XP SP3 then runs the next pass at once while the
 * gate can be captured (filter 0x141b9, pin 0x14b05). */
static BOOLEAN runFilter(AVS_OBJECT *filter, PFNKSFILTERPROCESS process, BOOLEAN tryLocks, AVS_LOCKS *locks)
{
    AVS_PROCESS_INDEX *snapshot = WkAvsAlloc(sizeof(*snapshot));
    BOOLEAN ready, commit = FALSE, control;
    ULONG i;
    if (!snapshot) return FALSE;
    *locks = lockPass(filter, tryLocks, &control);
    if (*locks != AvsLocked) {
        WkAvsFree(snapshot);
        return FALSE;
    }
    ready = !filter->Cleaning &&
            buildIndex(filter, snapshot);
    if (control) WkAvsUnlockControl(&filter->Control);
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
    }
    releaseProcessing(filter, TRUE);
    for (i = 0; i < snapshot->Count; ++i) dropFrom(snapshot->Entries[i].Pin, tryLocks);
    WkAvsFree(snapshot);
    return commit;
}

static BOOLEAN runPin(AVS_OBJECT *pin, BOOLEAN tryLocks, AVS_LOCKS *locks)
{
    PKSPIN publicPin = &pin->Public.Pin;
    const KSPIN_DISPATCH *dispatch;
    ULONG flags;
    BOOLEAN ready;
    NTSTATUS status;
    KIRQL old = PASSIVE_LEVEL;
#ifdef WK_AVSTREAM_TRACE
    static volatile LONG tracePasses;
    BOOLEAN trace = WhInterlockedAdd(&tracePasses, 1) <= 128;
#endif
    BOOLEAN control;
    *locks = lockPass(pin, tryLocks, &control);
    if (*locks != AvsLocked) return FALSE;
    dispatch = publicPin->Descriptor->Dispatch;
    flags = publicPin->Descriptor->Flags;
    /* XP SP3 0x2c96b: a pin with FRAMES_NOT_REQUIRED_FOR_PROCESSING gives
     * its queue no frame input to the pin's gate, so it processes without
     * frames. */
    ready = dispatch && dispatch->Process && eligibleState(pin) &&
            (WkAvsHasFrames(pin) || (flags & KSPIN_FLAG_FRAMES_NOT_REQUIRED_FOR_PROCESSING)) &&
            captureGate(pin);
#ifdef WK_AVSTREAM_TRACE
    if (trace) AVS_TRACE(("host: AVStream process pin %p state %u flags %08x ready %u\n",
                          pin, (ULONG)publicPin->DeviceState, flags, (ULONG)ready));
#endif
    if (ready) hold(pin);
    if (control) WkAvsUnlockControl(&pin->Filter->Control);
    if (!ready) {
        releaseProcessing(pin, TRUE);
        return FALSE;
    }
    if (flags & KSPIN_FLAG_DISPATCH_LEVEL_PROCESSING) KeRaiseIrql(DISPATCH_LEVEL, &old);
    status = dispatch->Process(publicPin);
    if (flags & KSPIN_FLAG_DISPATCH_LEVEL_PROCESSING) KeLowerIrql(old);
    gateInput(&pin->Gate, 1);
    ready = NT_SUCCESS(status) && status != STATUS_PENDING;
#ifdef WK_AVSTREAM_TRACE
    if (trace) AVS_TRACE(("host: AVStream process pin %p status %08x progress %u\n",
                          pin, (ULONG)status, (ULONG)ready));
#endif
    releaseProcessing(pin, TRUE);
    dropFrom(pin, tryLocks);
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

static BOOLEAN runProcessing(AVS_OBJECT *object, BOOLEAN tryLocks, AVS_LOCKS *locks)
{
    AVS_OBJECT *device = object->Device;
    BOOLEAN admitted, succeeded;
    KIRQL old;
    KeAcquireSpinLock(&device->PowerLock, &old);
    admitted = device->ProcessingOpen;
    if (admitted && !device->ProcessingCalls++) KeResetEvent(&device->ProcessingIdle);
    KeReleaseSpinLock(&device->PowerLock, old);
    *locks = AvsLocked;
    if (!admitted) return FALSE;
    succeeded = object->Type == AvsPin ? runPin(object, tryLocks, locks) :
                runFilter(object, filterProcess(object), tryLocks, locks);
    KeAcquireSpinLock(&device->PowerLock, &old);
    if (!--device->ProcessingCalls) KeSetEvent(&device->ProcessingIdle, IO_NO_INCREMENT, FALSE);
    KeReleaseSpinLock(&device->PowerLock, old);
    return succeeded;
}

/* Runs passes as XP SP3 0x14ac4 (pin) / 0x13fcf (filter): after a pass whose
 * Process returned success the next one runs while the object is ready;
 * after STATUS_PENDING, a failure or a pass that found the object not ready,
 * another runs only when a trigger came in during that pass (XP's trigger
 * count, reset before each pass), however many passes that takes. Returns
 * AvsLocked when done,
 * AvsControlBusy when the passes ran out with more to do (or control could
 * not be tried), so the caller queues the rest, and AvsProcessingBusy when a
 * try found the processing mutex held: its releaser runs them. */
static AVS_LOCKS processPasses(AVS_OBJECT *object, BOOLEAN tryLocks)
{
    ULONG passes = 0;
    BOOLEAN succeeded, again;
    AVS_LOCKS locks;
    KIRQL old;
    for (;;) {
        KeAcquireSpinLock(&object->StreamLock, &old);
        object->ProcessAgain = FALSE;
        KeReleaseSpinLock(&object->StreamLock, old);
        succeeded = runProcessing(object, tryLocks, &locks);
        if (locks != AvsLocked) return locks;
        KeAcquireSpinLock(&object->StreamLock, &old);
        again = succeeded || object->ProcessAgain;
        if (!again) object->ProcessBusy = FALSE;
        KeReleaseSpinLock(&object->StreamLock, old);
        if (!again || ++passes == AVS_PROCESS_PASSES) break;
    }
    return again ? AvsControlBusy : AvsLocked;
}

static VOID NTAPI processWork(PVOID context)
{
    AVS_OBJECT *object = context;
    if (processPasses(object, FALSE) != AvsLocked) ExQueueWorkItem(&object->ProcessWork, workQueue(processFlags(object)));
    else WkAvsDereference(object);
}

static BOOLEAN dispatchLevelProcessing(AVS_OBJECT *object)
{
    return object->Type == AvsPin ?
           !!(object->Public.Pin.Descriptor->Flags & KSPIN_FLAG_DISPATCH_LEVEL_PROCESSING) :
           !!(object->Public.Filter.Descriptor->Flags & KSFILTER_FLAG_DISPATCH_LEVEL_PROCESSING);
}

/* XP SP3 IKsProcessingObject::Process (pin 0x14999, filter likewise):
 * asynchronous, or a passive-only object above PASSIVE_LEVEL, queues the
 * object's work item; otherwise the caller runs the processing itself
 * (0x14a51). At PASSIVE_LEVEL XP waits for the processing mutex, the
 * caller's own hold included; above it XP only tries the mutex, and a busy
 * one is left to its releaser (flag 2, rerun at 0x1438e). Here control is
 * always taken before processing, and a caller may hold a processing mutex
 * of the filter, so the caller only tries control (see lockPass); only a
 * busy control (which XP does not take) sends the processing to the work
 * item. A pass
 * already running takes the request as one more trigger (XP's trigger
 * count, 0x1497c, rechecked at 0x14afd) and runs it again. */
static VOID attempt(AVS_OBJECT *object, BOOLEAN asynchronous)
{
    KIRQL old;
    BOOLEAN start, queue;
    KeAcquireSpinLock(&object->StreamLock, &old);
    start = !object->ProcessBusy;
    if (start) {
        object->ProcessBusy = TRUE;
        WkAvsReference(object);
        ExInitializeWorkItem(&object->ProcessWork, processWork, object);
    } else object->ProcessAgain = TRUE;
    KeReleaseSpinLock(&object->StreamLock, old);
    if (!start) return;
    if (!asynchronous) {
        AVS_LOCKS result = processPasses(object, TRUE);
        if (result == AvsLocked) {
            WkAvsDereference(object);
            return;
        }
        if (result == AvsProcessingBusy) {
            /* A release that came in between found this attempt still
             * busy and left a trigger: the work item runs it. */
            KeAcquireSpinLock(&object->StreamLock, &old);
            queue = object->ProcessAgain;
            if (!queue) object->ProcessBusy = FALSE;
            KeReleaseSpinLock(&object->StreamLock, old);
            if (!queue) {
                WkAvsDereference(object);
                return;
            }
        }
    }
    ExQueueWorkItem(&object->ProcessWork, workQueue(processFlags(object)));
}

VOID WkAvsTriggerPin(AVS_OBJECT *pin)
{
    ULONG flags = pin->Public.Pin.Descriptor->Flags;
    if (!(flags & KSPIN_FLAG_DO_NOT_INITIATE_PROCESSING))
        attempt(processingOwner(pin), TRUE);
}

/* XP SP3 KsPinAttemptProcessing (0x14c01) and KsFilterAttemptProcessing
 * (0x13abf): count a trigger, capture the AND gate and, if it opened,
 * Process(Asynchronous). A pin of a filter-centric filter attempts the
 * filter. */
static VOID attemptProcessing(AVS_OBJECT *object, BOOLEAN asynchronous)
{
    attempt(object, (BOOLEAN)(asynchronous ||
                             (!dispatchLevelProcessing(object) && KeGetCurrentIrql() > PASSIVE_LEVEL)));
}

VOID NTAPI KsPinAttemptProcessing(PKSPIN publicPin, BOOLEAN async)
{
    AVS_OBJECT *pin = WkAvsObject(publicPin);
    if (pin && pin->Type == AvsPin) attemptProcessing(processingOwner(pin), async);
}

VOID NTAPI KsFilterAttemptProcessing(PKSFILTER publicFilter, BOOLEAN async)
{
    AVS_OBJECT *filter = WkAvsObject(publicFilter);
    if (filter && filter->Type == AvsFilter && filterProcess(filter)) attemptProcessing(filter, async);
}
