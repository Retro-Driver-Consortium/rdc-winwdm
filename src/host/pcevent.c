/* Kernel Streaming events, clocks and allocators of the host's PortCls
 * filters and pins.
 *
 * Events: IOCTL_KS_ENABLE_EVENT / IOCTL_KS_DISABLE_EVENT on filters, pins and
 * clocks. The host itself generates KSEVENT_CONNECTION_ENDOFSTREAM,
 * KSEVENT_LOOPEDSTREAMING_POSITION and the clock's position and interval
 * marks; events listed in a miniport's automation tables go to the
 * miniport's handler, which adds them to the port's list through IPortEvents
 * and fires them with GenerateEventList. Notification by event or semaphore
 * handle (user mode), event or semaphore object and DPC (kernel mode).
 *
 * Clocks: KSNAME_Clock opened relative to a wave pin. Time is the pin's
 * played byte count in 100 ns units; physical time comes from the
 * performance counter.
 *
 * Allocators: KSNAME_Allocator opened relative to a pin; a default
 * non-paged frame allocator with the requested framing. */
#include "pcint.h"

NTKERNELAPI LONG NTAPI KeReleaseSemaphore(PRKSEMAPHORE semaphore, KPRIORITY increment, LONG adjustment, BOOLEAN wait);

extern const GUID KSPROPSETID_Connection;
static const GUID eventConnection = {STATIC_KSEVENTSETID_Connection};
static const GUID eventLooped = {STATIC_KSEVENTSETID_LoopedStreaming};
static const GUID eventClock = {STATIC_KSEVENTSETID_Clock};
static const GUID propClock = {STATIC_KSPROPSETID_Clock};
static const GUID propAllocator = {STATIC_KSPROPSETID_StreamAllocator};
static const GUID methodAllocator = {STATIC_KSMETHODSETID_StreamAllocator};

typedef struct PC_EVENT {
    KSEVENT_ENTRY Entry;               /* handed to miniports */
    LIST_ENTRY Link;                   /* PcEventList */
    PVOID Owner;                       /* PC_FILTER, PC_PIN or PC_CLOCK */
    PC_PORT *Port;
    PFILE_OBJECT File;
    PKSEVENTDATA Identity;             /* caller's KSEVENTDATA address */
    GUID Set;
    ULONG Id, PinId, NodeId;
    ULONG Type;
    PVOID Target;                      /* event, semaphore or DPC */
    BOOLEAN Referenced, OnPortList, Fired, OneShot;
    LONG Adjustment;
    PVOID DpcArgument;
    LONGLONG Mark, Interval;
    const PCEVENT_ITEM *Item;
    KSEVENTDATA Data;
} PC_EVENT;

static LIST_ENTRY events;
static KSPIN_LOCK eventLock;
static BOOLEAN ready;

static void init(void)
{
    if (!ready) { InitializeListHead(&events); KeInitializeSpinLock(&eventLock); ready = TRUE; }
}

static BOOLEAN sameGuid(const GUID *a, const GUID *b) { return PcGuidEqual(a, b); }

static void signal(PC_EVENT *e)
{
    switch (e->Type) {
    case KSEVENTF_EVENT_HANDLE: case KSEVENTF_EVENT_OBJECT:
        KeSetEvent(e->Target, 0, FALSE);
        break;
    case KSEVENTF_SEMAPHORE_HANDLE: case KSEVENTF_SEMAPHORE_OBJECT:
        KeReleaseSemaphore(e->Target, 0, e->Adjustment ? e->Adjustment : 1, FALSE);
        break;
    case KSEVENTF_DPC:
        KeInsertQueueDpc(e->Target, e->DpcArgument, NULL);
        break;
    }
    e->Fired = TRUE;
}

static void release(PC_EVENT *e)
{
    if (e->Item && e->Item->Handler && e->Port) {
        PCEVENT_REQUEST r;
        WhZero(&r, sizeof(r));
        r.MajorTarget = (PUNKNOWN)e->Port->Miniport;
        r.Node = e->NodeId;
        r.EventItem = e->Item;
        r.EventEntry = &e->Entry;
        r.Verb = PCEVENT_VERB_REMOVE;
        ((NTSTATUS (NTAPI *)(PPCEVENT_REQUEST))e->Item->Handler)(&r);
    }
    if (e->Referenced) ObDereferenceObject(e->Target);
    WhFree(e);
}

/* Fires the host-generated events of one object. Called at <= DISPATCH_LEVEL. */
void PcSignalEvents(PVOID owner, const GUID *set, ULONG id)
{
    LIST_ENTRY *l, oneShot;
    KIRQL old;
    init();
    InitializeListHead(&oneShot);
    KeAcquireSpinLock(&eventLock, &old);
    for (l = events.Flink; l != &events;) {
        PC_EVENT *e = CONTAINING_RECORD(l, PC_EVENT, Link);
        l = l->Flink;
        if (e->Owner == owner && e->Id == id && sameGuid(&e->Set, set) && !e->OnPortList) {
            signal(e);
            if (e->OneShot) { RemoveEntryList(&e->Link); InsertTailList(&oneShot, &e->Link); }
        }
    }
    KeReleaseSpinLock(&eventLock, old);
    while (!IsListEmpty(&oneShot)) {
        /* A statement of its own: the 2000 DDK's RemoveHeadList is a macro of more than one. */
        LIST_ENTRY *e = RemoveHeadList(&oneShot);
        release(CONTAINING_RECORD(e, PC_EVENT, Link));
    }
}

/* Position-dependent events of a pin and of its clocks: bytes is the pin's
 * played (or captured) byte count, perSecond its byte rate. */
void PcCheckPositionEvents(PC_PIN *pin, ULONGLONG bytes, ULONG perSecond)
{
    LIST_ENTRY *l;
    KIRQL old, eventIrql;
    PVOID clock;
    LONGLONG time = perSecond ? (LONGLONG)(bytes * WK_U64C(10000000) / perSecond) : 0;
    init();
    /* Keep the published clock stable until its event scan finishes. */
    KeAcquireSpinLock(&pin->Lock, &old);
    if (pin->Closed || pin->Removed) {
        KeReleaseSpinLock(&pin->Lock, old);
        return;
    }
    clock = pin->Clock;
    KeAcquireSpinLock(&eventLock, &eventIrql);
    for (l = events.Flink; l != &events; l = l->Flink) {
        PC_EVENT *e = CONTAINING_RECORD(l, PC_EVENT, Link);
        if (e->Owner == pin && e->Id == KSEVENT_LOOPEDSTREAMING_POSITION && sameGuid(&e->Set, &eventLooped)) {
            if (!e->Fired && (ULONGLONG)e->Mark <= bytes) signal(e);
        } else if (clock && e->Owner == clock && sameGuid(&e->Set, &eventClock)) {
            if (e->Id == KSEVENT_CLOCK_POSITION_MARK) {
                if (!e->Fired && e->Mark <= time) signal(e);
            } else if (e->Id == KSEVENT_CLOCK_INTERVAL_MARK && e->Interval > 0) {
                if (e->Mark <= time) {
                    signal(e);
                    while (e->Mark <= time) e->Mark += e->Interval;
                }
            }
        }
    }
    KeReleaseSpinLock(&eventLock, eventIrql);
    KeReleaseSpinLock(&pin->Lock, old);
}

/* Removes every event enabled through a file object (handle close). */
void PcDisableFileEvents(PFILE_OBJECT file)
{
    LIST_ENTRY *l, gone;
    KIRQL old;
    init();
    InitializeListHead(&gone);
    KeAcquireSpinLock(&eventLock, &old);
    for (l = events.Flink; l != &events;) {
        PC_EVENT *e = CONTAINING_RECORD(l, PC_EVENT, Link);
        l = l->Flink;
        if (e->File == file) { RemoveEntryList(&e->Link); InsertTailList(&gone, &e->Link); }
    }
    KeReleaseSpinLock(&eventLock, old);
    while (!IsListEmpty(&gone)) {
        LIST_ENTRY *e = RemoveHeadList(&gone);
        release(CONTAINING_RECORD(e, PC_EVENT, Link));
    }
}

static const PCEVENT_ITEM *findEvent(const PCAUTOMATION_TABLE *t, const GUID *set, ULONG id)
{
    ULONG i;
    if (!t || !t->Events) return NULL;
    for (i = 0; i < t->EventCount; ++i) {
        const PCEVENT_ITEM *item = (const PCEVENT_ITEM *)((const UCHAR *)t->Events + i * t->EventItemSize);
        if (item->Set && sameGuid(item->Set, set) && item->Id == id) return item;
    }
    return NULL;
}

static NTSTATUS reference(PC_EVENT *e, PIRP irp, HANDLE handle, BOOLEAN eventObject)
{
    POBJECT_TYPE *type = (POBJECT_TYPE *)WhSystemRoutine(eventObject ? "ExEventObjectType" : "ExSemaphoreObjectType");
    NTSTATUS status = ObReferenceObjectByHandle(handle, eventObject ? EVENT_MODIFY_STATE : SEMAPHORE_MODIFY_STATE,
                                                type ? *type : NULL, irp->RequestorMode, &e->Target, NULL);
    if (NT_SUCCESS(status)) e->Referenced = TRUE;
    return status;
}

NTSTATUS PcEnableEvent(PIRP irp, PIO_STACK_LOCATION s, ULONG type, PVOID object)
{
    ULONG in = s->Parameters.DeviceIoControl.InputBufferLength, out = s->Parameters.DeviceIoControl.OutputBufferLength;
    PVOID userIn = s->Parameters.DeviceIoControl.Type3InputBuffer;
    PKSEVENTDATA userData = irp->UserBuffer;
    UCHAR request[sizeof(KSE_NODE) + 8];
    PKSEVENT ev = (PKSEVENT)request;
    UCHAR data[sizeof(KSEVENT_TIME_INTERVAL) + 16];
    PC_EVENT *e;
    PC_PORT *port = NULL;
    PC_PIN *pin = NULL;
    const PCAUTOMATION_TABLE *table = NULL;
    NTSTATUS status;
    KIRQL old;
    init();
    if (in < sizeof(KSEVENT) || !userIn) return STATUS_INVALID_BUFFER_SIZE;
    if (in > sizeof(request)) in = sizeof(request);
    WhZero(request, sizeof(request));
    WhCopy(request, userIn, in);
    if (ev->Flags & (KSEVENT_TYPE_BASICSUPPORT | KSEVENT_TYPE_SETSUPPORT | KSEVENT_TYPE_QUERYBUFFER)) return STATUS_NOT_FOUND;
    if (out < sizeof(KSEVENTDATA) || !userData) return STATUS_INVALID_BUFFER_SIZE;
    if (out > sizeof(data)) out = sizeof(data);
    WhZero(data, sizeof(data));
    WhCopy(data, userData, out);
    e = WhAlloc(NonPagedPool, sizeof(*e));
    if (!e) return STATUS_INSUFFICIENT_RESOURCES;
    e->Owner = object;
    e->File = s->FileObject;
    e->Identity = userData;
    e->Set = ev->Set;
    e->Id = ev->Id;
    e->NodeId = ULONG_MAX;
    e->PinId = ULONG_MAX;
    e->OneShot = (ev->Flags & KSEVENT_TYPE_ONESHOT) != 0;
    WhCopy(&e->Data, data, sizeof(KSEVENTDATA));
    e->Type = e->Data.NotificationType;
    e->Entry.EventData = &e->Data;
    e->Entry.NotificationType = e->Type;
    e->Entry.FileObject = s->FileObject;
    e->Entry.Object = object;
    InitializeListHead(&e->Entry.ListEntry);
    switch (e->Type) {
    case KSEVENTF_EVENT_HANDLE:
        status = reference(e, irp, e->Data.EventHandle.Event, TRUE);
        break;
    case KSEVENTF_SEMAPHORE_HANDLE:
        e->Adjustment = e->Data.SemaphoreHandle.Adjustment;
        status = reference(e, irp, e->Data.SemaphoreHandle.Semaphore, FALSE);
        break;
    case KSEVENTF_EVENT_OBJECT: case KSEVENTF_SEMAPHORE_OBJECT: case KSEVENTF_DPC:
        if (irp->RequestorMode != KernelMode) { status = STATUS_INVALID_PARAMETER; break; }
        e->Target = e->Type == KSEVENTF_DPC ? (PVOID)e->Data.Dpc.Dpc : e->Data.EventObject.Event;
        e->Adjustment = e->Type == KSEVENTF_SEMAPHORE_OBJECT ? e->Data.SemaphoreObject.Adjustment : 0;
        e->DpcArgument = userData;
        status = e->Target ? STATUS_SUCCESS : STATUS_INVALID_PARAMETER;
        break;
    default:
        status = STATUS_INVALID_PARAMETER;
    }
    if (!NT_SUCCESS(status)) { WhFree(e); return status; }
    /* Host-generated events. */
    if (type == PC_OBJ_PIN && sameGuid(&e->Set, &eventConnection) && e->Id == KSEVENT_CONNECTION_ENDOFSTREAM) status = STATUS_SUCCESS;
    else if (type == PC_OBJ_PIN && sameGuid(&e->Set, &eventLooped) && e->Id == KSEVENT_LOOPEDSTREAMING_POSITION) {
        if (out < sizeof(LOOPEDSTREAMING_POSITION_EVENT_DATA)) status = STATUS_INVALID_BUFFER_SIZE;
        else e->Mark = (LONGLONG)((PLOOPEDSTREAMING_POSITION_EVENT_DATA)data)->Position;
    } else if (type == PC_OBJ_CLOCK && sameGuid(&e->Set, &eventClock) && e->Id == KSEVENT_CLOCK_POSITION_MARK) {
        if (out < sizeof(KSEVENT_TIME_MARK)) status = STATUS_INVALID_BUFFER_SIZE;
        else e->Mark = ((PKSEVENT_TIME_MARK)data)->MarkTime;
    } else if (type == PC_OBJ_CLOCK && sameGuid(&e->Set, &eventClock) && e->Id == KSEVENT_CLOCK_INTERVAL_MARK) {
        if (out < sizeof(KSEVENT_TIME_INTERVAL)) status = STATUS_INVALID_BUFFER_SIZE;
        else {
            e->Interval = ((PKSEVENT_TIME_INTERVAL)data)->Interval;
            e->Mark = ((PKSEVENT_TIME_INTERVAL)data)->TimeBase + e->Interval;
        }
    } else {
        /* Miniport events from the filter, pin or node automation tables. */
        if (type == PC_OBJ_FILTER) port = ((PC_FILTER *)object)->Port;
        else if (type == PC_OBJ_PIN) { pin = object; port = pin->Port; }
        if (!port) status = STATUS_NOT_FOUND;
        else {
            PPCFILTER_DESCRIPTOR d = port->Description;
            if (ev->Flags & KSEVENT_TYPE_TOPOLOGY) {
                ULONG node = ((PKSE_NODE)ev)->NodeId;
                if (in < sizeof(KSE_NODE) || node >= d->NodeCount) status = STATUS_INVALID_DEVICE_REQUEST;
                else {
                    table = ((const PCNODE_DESCRIPTOR *)((const UCHAR *)d->Nodes + node * d->NodeSize))->AutomationTable;
                    e->NodeId = node;
                }
            } else if (pin) {
                table = ((const PCPIN_DESCRIPTOR *)((const UCHAR *)d->Pins + pin->PinId * d->PinSize))->AutomationTable;
                e->PinId = pin->PinId;
                if (!findEvent(table, &e->Set, e->Id)) table = d->AutomationTable;
            } else table = d->AutomationTable;
            if (NT_SUCCESS(status)) {
                e->Item = findEvent(table, &e->Set, e->Id);
                if (!e->Item || !e->Item->Handler) status = STATUS_NOT_FOUND;
            }
            if (NT_SUCCESS(status)) {
                PCEVENT_REQUEST r;
                WhZero(&r, sizeof(r));
                e->Port = port;
                r.MajorTarget = (PUNKNOWN)port->Miniport;
                r.MinorTarget = pin ? (PUNKNOWN)pin->Stream : NULL;
                r.Node = e->NodeId;
                r.EventItem = e->Item;
                r.EventEntry = &e->Entry;
                r.Verb = PCEVENT_VERB_ADD;
                r.Irp = irp;
                status = ((NTSTATUS (NTAPI *)(PPCEVENT_REQUEST))e->Item->Handler)(&r);
                if (!NT_SUCCESS(status)) e->Item = NULL;
            }
        }
    }
    if (!NT_SUCCESS(status)) {
        if (e->Referenced) ObDereferenceObject(e->Target);
        WhFree(e);
        return status;
    }
    KeAcquireSpinLock(&eventLock, &old);
    InsertTailList(&events, &e->Link);
    KeReleaseSpinLock(&eventLock, old);
    WhLog("portcls: event %G/%u enabled (notification %u)\n", &e->Set, e->Id, e->Type);
    return STATUS_SUCCESS;
}

NTSTATUS PcDisableEvent(PIRP irp, PIO_STACK_LOCATION s)
{
    PKSEVENTDATA identity = s->Parameters.DeviceIoControl.Type3InputBuffer;
    LIST_ENTRY *l, gone;
    KIRQL old;
    BOOLEAN found = FALSE;
    (void)irp;
    init();
    if (!identity || !s->Parameters.DeviceIoControl.InputBufferLength) { PcDisableFileEvents(s->FileObject); return STATUS_SUCCESS; }
    InitializeListHead(&gone);
    KeAcquireSpinLock(&eventLock, &old);
    for (l = events.Flink; l != &events;) {
        PC_EVENT *e = CONTAINING_RECORD(l, PC_EVENT, Link);
        l = l->Flink;
        if (e->File == s->FileObject && e->Identity == identity) {
            RemoveEntryList(&e->Link);
            if (e->OnPortList) RemoveEntryList(&e->Entry.ListEntry);
            InsertTailList(&gone, &e->Link);
            found = TRUE;
        }
    }
    KeReleaseSpinLock(&eventLock, old);
    while (!IsListEmpty(&gone)) {
        LIST_ENTRY *e = RemoveHeadList(&gone);
        release(CONTAINING_RECORD(e, PC_EVENT, Link));
    }
    return found ? STATUS_SUCCESS : STATUS_UNSUCCESSFUL;
}

/* IPortEvents: miniports add their entries to the port's list and fire them. */
void PcPortAddEvent(PC_PORT *port, PKSEVENT_ENTRY entry)
{
    PC_EVENT *e = CONTAINING_RECORD(entry, PC_EVENT, Entry);
    KIRQL old;
    (void)port;
    init();
    KeAcquireSpinLock(&eventLock, &old);
    e->OnPortList = TRUE;
    KeReleaseSpinLock(&eventLock, old);
}

void PcPortGenerateEvents(PC_PORT *port, const GUID *set, ULONG id, BOOLEAN pinEvent, ULONG pinId, BOOLEAN nodeEvent, ULONG node)
{
    LIST_ENTRY *l;
    KIRQL old;
    ULONG fired = 0;
    init();
    KeAcquireSpinLock(&eventLock, &old);
    for (l = events.Flink; l != &events; l = l->Flink) {
        PC_EVENT *e = CONTAINING_RECORD(l, PC_EVENT, Link);
        if (!e->OnPortList || e->Port != port || e->Id != id || (set && !sameGuid(&e->Set, set))) continue;
        if (pinEvent && e->PinId != pinId) continue;
        if (nodeEvent && e->NodeId != node) continue;
        signal(e);
        ++fired;
    }
    KeReleaseSpinLock(&eventLock, old);
    if (fired) WhLog("portcls: miniport event %G/%u fired %u entr%s\n", set, id, fired, fired == 1 ? "y" : "ies");
}

/* ------------------------------------------------------------------ clock */

typedef struct PC_CLOCK {
    ULONG Type;
    PC_PIN *Pin;                       /* referenced until clock close */
} PC_CLOCK;

static LONGLONG physicalTime(void)
{
    LARGE_INTEGER frequency, now = KeQueryPerformanceCounter(&frequency);
    if (!frequency.QuadPart) return 0;
    return (LONGLONG)((ULONGLONG)now.QuadPart / (ULONGLONG)frequency.QuadPart * WK_U64C(10000000) +
                      (ULONGLONG)now.QuadPart % (ULONGLONG)frequency.QuadPart * WK_U64C(10000000) / (ULONGLONG)frequency.QuadPart);
}

static LONGLONG clockTime(PC_CLOCK *c)
{
    PC_PIN *pin = c->Pin;
    ULONG rate = PcPinByteRate(pin);
    /* A closed pin has zero stream position, as after a stop. The
     * position helper admits live miniport calls through stream rundown. */
    return rate ? (LONGLONG)(PcPinPosition(pin) * WK_U64C(10000000) / rate) : 0;
}

static LONGLONG FASTCALL fnTime(PFILE_OBJECT file) { return clockTime(file->FsContext); }
static LONGLONG FASTCALL fnPhysical(PFILE_OBJECT file) { (void)file; return physicalTime(); }
static LONGLONG FASTCALL fnCorrelated(PFILE_OBJECT file, PLONGLONG system) { *system = physicalTime(); return clockTime(file->FsContext); }
static LONGLONG FASTCALL fnCorrelatedPhysical(PFILE_OBJECT file, PLONGLONG system) { (void)file; return *system = physicalTime(); }

static BOOLEAN createName(PFILE_OBJECT file, const WCHAR *guid, PVOID *data, ULONG bytes)
{
    UNICODE_STRING *n = &file->FileName;
    PCWSTR p = n->Buffer;
    ULONG chars = n->Length / 2, i, skip = 0;
    if (chars && p[0] == L'\\') skip = 1;
    if (chars < skip + 39) return FALSE;
    for (i = 0; i < 38; ++i) {
        WCHAR a = p[skip + i], b = guid[i];
        if (a >= 'a' && a <= 'z') a -= 32;
        if (a != b) return FALSE;
    }
    if (p[skip + 38] != L'\\' || (chars - skip - 39) * 2 < bytes) return FALSE;
    *data = (PVOID)(p + skip + 39);
    return TRUE;
}

BOOLEAN PcIsClockCreate(PFILE_OBJECT file)
{
    PVOID data;
    return createName(file, L"{53172480-4791-11D0-A5D6-28DB04C10000}", &data, sizeof(KSCLOCK_CREATE));
}

BOOLEAN PcIsAllocatorCreate(PFILE_OBJECT file)
{
    PVOID data;
    return createName(file, L"{642F5D00-4791-11D0-A5D6-28DB04C10000}", &data, sizeof(KSALLOCATOR_FRAMING));
}

NTSTATUS PcClockCreate(PC_PIN *pin, PFILE_OBJECT file)
{
    PC_CLOCK *c;
    KIRQL old;
    NTSTATUS status;
    c = WhAlloc(NonPagedPool, sizeof(*c));
    if (!c) return STATUS_INSUFFICIENT_RESOURCES;
    c->Type = PC_OBJ_CLOCK;
    c->Pin = pin;
    KeAcquireSpinLock(&pin->Lock, &old);
    if (pin->Closed || pin->Removed) status = STATUS_INVALID_DEVICE_STATE;
    else if (pin->Clock) status = STATUS_DEVICE_BUSY;
    else {
        PcPinAddRef(pin);
        pin->Clock = c;
        status = STATUS_SUCCESS;
    }
    KeReleaseSpinLock(&pin->Lock, old);
    if (!NT_SUCCESS(status)) {
        WhFree(c);
        return status;
    }
    file->FsContext = c;
    file->FsContext2 = NULL;
    WhLog("portcls: clock opened on pin %u\n", pin->PinId);
    return STATUS_SUCCESS;
}

void PcClockClose(PVOID clock)
{
    PC_CLOCK *c = clock;
    PC_PIN *pin = c->Pin;
    KIRQL old;
    KeAcquireSpinLock(&pin->Lock, &old);
    pin->Clock = NULL;
    KeReleaseSpinLock(&pin->Lock, old);
    WhFree(c);
    PcPinRelease(pin);
}

static NTSTATUS put(PVOID out, ULONG capacity, const VOID *data, ULONG bytes, ULONG_PTR *information)
{
    *information = bytes;
    if (!capacity) return STATUS_BUFFER_OVERFLOW;
    if (capacity < bytes) return STATUS_BUFFER_TOO_SMALL;
    WhCopy(out, data, bytes);
    return STATUS_SUCCESS;
}

NTSTATUS PcClockProperty(PVOID clock, PIRP irp, PKSPROPERTY p, PVOID out, ULONG capacity, ULONG_PTR *information)
{
    PC_CLOCK *c = clock;
    *information = 0;
    if (!sameGuid(&p->Set, &propClock) || !(p->Flags & KSPROPERTY_TYPE_GET)) return STATUS_NOT_FOUND;
    switch (p->Id) {
    case KSPROPERTY_CLOCK_TIME: { LONGLONG t = clockTime(c); return put(out, capacity, &t, sizeof(t), information); }
    case KSPROPERTY_CLOCK_PHYSICALTIME: { LONGLONG t = physicalTime(); return put(out, capacity, &t, sizeof(t), information); }
    case KSPROPERTY_CLOCK_CORRELATEDTIME: case KSPROPERTY_CLOCK_CORRELATEDPHYSICALTIME: {
        KSCORRELATED_TIME t;
        t.SystemTime = physicalTime();
        t.Time = p->Id == KSPROPERTY_CLOCK_CORRELATEDTIME ? clockTime(c) : t.SystemTime;
        return put(out, capacity, &t, sizeof(t), information);
    }
    case KSPROPERTY_CLOCK_RESOLUTION: {
        KSRESOLUTION r;
        r.Granularity = 10000;                 /* the port updates positions every 10 ms */
        r.Error = 100000;
        return put(out, capacity, &r, sizeof(r), information);
    }
    case KSPROPERTY_CLOCK_STATE: {
        PC_PIN *pin = c->Pin;
        KSSTATE state;
        KIRQL old;
        KeAcquireSpinLock(&pin->Lock, &old);
        state = pin->Closed || pin->Removed ? KSSTATE_STOP : pin->State;
        KeReleaseSpinLock(&pin->Lock, old);
        return put(out, capacity, &state, sizeof(state), information);
    }
    case KSPROPERTY_CLOCK_FUNCTIONTABLE: {
        KSCLOCK_FUNCTIONTABLE f;
        if (irp->RequestorMode != KernelMode) return STATUS_INVALID_DEVICE_REQUEST;
        f.GetTime = fnTime;
        f.GetPhysicalTime = fnPhysical;
        f.GetCorrelatedTime = fnCorrelated;
        f.GetCorrelatedPhysicalTime = fnCorrelatedPhysical;
        return put(out, capacity, &f, sizeof(f), information);
    }
    }
    return STATUS_NOT_FOUND;
}

/* -------------------------------------------------------------- allocator */

typedef struct PC_ALLOCATOR {
    ULONG Type;
    KSALLOCATOR_FRAMING Framing;
    LONG Allocated;
} PC_ALLOCATOR;

static NTSTATUS NTAPI allocateFrame(PFILE_OBJECT file, PVOID *frame)
{
    PC_ALLOCATOR *a = file->FsContext;
    if ((ULONG)a->Allocated >= a->Framing.Frames) return STATUS_INSUFFICIENT_RESOURCES;
    *frame = WhAlloc(NonPagedPool, a->Framing.FrameSize ? a->Framing.FrameSize : PAGE_SIZE);
    if (!*frame) return STATUS_INSUFFICIENT_RESOURCES;
    WhInterlockedAdd(&a->Allocated, 1);
    return STATUS_SUCCESS;
}

static VOID NTAPI freeFrame(PFILE_OBJECT file, PVOID frame)
{
    PC_ALLOCATOR *a = file->FsContext;
    if (!frame) return;
    WhFree(frame);
    WhInterlockedAdd(&a->Allocated, -1);
}

NTSTATUS PcAllocatorCreate(PC_PIN *pin, PFILE_OBJECT file)
{
    PKSALLOCATOR_FRAMING framing;
    PC_ALLOCATOR *a;
    if (!createName(file, L"{642F5D00-4791-11D0-A5D6-28DB04C10000}", (PVOID *)&framing, sizeof(*framing)))
        return STATUS_INVALID_PARAMETER;
    if (!framing->Frames || framing->Frames > 1024 || framing->FrameSize > 0x100000) return STATUS_INVALID_PARAMETER;
    a = WhAlloc(NonPagedPool, sizeof(*a));
    if (!a) return STATUS_INSUFFICIENT_RESOURCES;
    a->Type = PC_OBJ_ALLOCATOR;
    WhCopy(&a->Framing, framing, sizeof(*framing));
    file->FsContext = a;
    file->FsContext2 = NULL;
    WhLog("portcls: allocator on pin %u, %u frame(s) of %u bytes\n", pin->PinId, framing->Frames, framing->FrameSize);
    return STATUS_SUCCESS;
}

void PcAllocatorClose(PVOID allocator) { WhFree(allocator); }

NTSTATUS PcAllocatorProperty(PVOID allocator, PIRP irp, PKSPROPERTY p, PVOID out, ULONG capacity, ULONG_PTR *information)
{
    PC_ALLOCATOR *a = allocator;
    *information = 0;
    if (!sameGuid(&p->Set, &propAllocator) || !(p->Flags & KSPROPERTY_TYPE_GET)) return STATUS_NOT_FOUND;
    if (p->Id == KSPROPERTY_STREAMALLOCATOR_STATUS) {
        KSSTREAMALLOCATOR_STATUS s;
        WhZero(&s, sizeof(s));
        s.Framing = a->Framing;
        s.AllocatedFrames = (ULONG)a->Allocated;
        return put(out, capacity, &s, sizeof(s), information);
    }
    if (p->Id == KSPROPERTY_STREAMALLOCATOR_FUNCTIONTABLE) {
        KSSTREAMALLOCATOR_FUNCTIONTABLE f;
        if (irp->RequestorMode != KernelMode) return STATUS_INVALID_DEVICE_REQUEST;
        f.AllocateFrame = (PFNALLOCATOR_ALLOCATEFRAME)allocateFrame;
        f.FreeFrame = (PFNALLOCATOR_FREEFRAME)freeFrame;
        return put(out, capacity, &f, sizeof(f), information);
    }
    return STATUS_NOT_FOUND;
}

/* KSMETHOD_STREAMALLOCATOR_ALLOC / _FREE for kernel-mode clients. */
NTSTATUS PcAllocatorMethod(PFILE_OBJECT file, PIRP irp, PKSMETHOD m, PVOID data, ULONG bytes, ULONG_PTR *information)
{
    *information = 0;
    if (irp->RequestorMode != KernelMode) return STATUS_INVALID_DEVICE_REQUEST;
    if (!sameGuid(&m->Set, &methodAllocator) || bytes < sizeof(PVOID)) return STATUS_NOT_FOUND;
    if (m->Id == KSMETHOD_STREAMALLOCATOR_ALLOC) {
        NTSTATUS status = allocateFrame(file, (PVOID *)data);
        if (NT_SUCCESS(status)) *information = sizeof(PVOID);
        return status;
    }
    if (m->Id == KSMETHOD_STREAMALLOCATOR_FREE) { freeFrame(file, *(PVOID *)data); return STATUS_SUCCESS; }
    return STATUS_NOT_FOUND;
}
