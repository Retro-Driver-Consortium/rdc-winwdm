/* The hosted audio settings and the shared levels of the wave outputs on NT
 * 3.1 to 4.0 (design record 0181, sections 4.1, 4.3 and 6.4).
 *
 * One spin lock covers the table, the streams and the waiting requests. A
 * waiting request is taken off the list only once its cancel routine has
 * been taken back; otherwise that routine, which has been called, takes it.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "pcint.h"
#include "wkmixio.h"

#define AUDIO_STREAMS 128
#define AUDIO_WAITS 256
#define AUDIO_NAME 240                 /* a level key's name; NT's limit is 255 */

/* The levels of one key under Levels: those in force, from the first request
 * that needs them until the host ends. The registry is read for them once
 * and only written after that, so nothing that comes, goes or fails to be
 * saved brings another level back. Whatever has the same key shares them:
 * a pin under several interfaces, a device at each attachment, and devices
 * of one kind that have no instance ID of their own. */
typedef struct AUDIO_LEVELS {
    struct AUDIO_LEVELS *Next;
    UNICODE_STRING Name;               /* the key's; the registry's rule for letter case */
    ULONG Level[3];                    /* master, wave, mutes: the saved value */
    ULONG Active, Changes;
    BOOLEAN Dirty;
} AUDIO_LEVELS;

/* A pin of an interface, while that is enabled. */
typedef struct AUDIO_OUTPUT {
    struct AUDIO_OUTPUT *Next;
    ULONG Interface, Pin;
    AUDIO_LEVELS *Levels;
} AUDIO_OUTPUT;

WK_AUDIO_POLICY WhAudioPolicy;
static KSPIN_LOCK audioLock;
static AUDIO_LEVELS *levels;           /* added to under both locks, never taken from */
static AUDIO_OUTPUT *outputs;
static volatile ULONG retirals;        /* WhAudioRetire calls; written under the interface lock */
static struct { PFILE_OBJECT File; AUDIO_LEVELS *Levels; } streams[AUDIO_STREAMS];
static LIST_ENTRY waits;
static ULONG waitCount, generation;
static WORK_QUEUE_ITEM saveWork;
static BOOLEAN saveQueued;

/* ------------------------------------------------------------- settings */

/* Read once, at the host's start; a change applies at the next one. */
VOID WhAudioInit(PUNICODE_STRING registryPath)
{
    WK_POLICY_U32 settings[WK_AUDIO_SETTINGS];
    OBJECT_ATTRIBUTES attributes;
    HANDLE key;
    unsigned i;
    BOOLEAN opened;
    KeInitializeSpinLock(&audioLock);
    InitializeListHead(&waits);
    generation = 1;
    InitializeObjectAttributes(&attributes, registryPath, OBJ_CASE_INSENSITIVE, NULL, NULL);
    opened = (BOOLEAN)NT_SUCCESS(ZwOpenKey(&key, KEY_QUERY_VALUE, &attributes));
    for (i = 0; i < WK_AUDIO_SETTINGS; ++i) {
        const char *text = WkAudioSettingName(i);
        ULONG value = 0, bytes = sizeof(value), type = 0, n = 0;
        WCHAR name[32];
        NTSTATUS status = STATUS_OBJECT_NAME_NOT_FOUND;
        int invalid;
        do name[n] = (WCHAR)text[n]; while (text[n++]);
        if (opened) status = WhQueryValue(key, name, &type, &value, &bytes);
        settings[i] = WkAudioSettingValue(i, NT_SUCCESS(status) || status == STATUS_BUFFER_OVERFLOW, type,
                                          NT_SUCCESS(status) ? bytes : 0, value, &invalid);
        if (invalid)
            WhLog("host: %S is not a DWORD of 0 to %u, %u used\n", name, WkAudioSettingLast(i), settings[i]);
    }
    if (opened) ZwClose(key);
    WkAudioPolicyDecide(&WhAudioPolicy, settings, WhProcessorSignature());
}

/* --------------------------------------------------------------- levels */

/* Reads or writes the levels of a name, in the system process. */
static NTSTATUS levelRegistry(PCWSTR name, ULONG *level, BOOLEAN save)
{
    HANDLE root = NULL, list = NULL, key = NULL;
    ULONG type = 0, bytes = 3 * sizeof(ULONG), saved[3];
    NTSTATUS status = WhOpenKey(&root, NULL, WhHostRegistryPath.Buffer, FALSE);
    if (!NT_SUCCESS(status)) return status;
    status = WhOpenKey(&list, root, L"Levels", save);
    if (NT_SUCCESS(status)) status = WhOpenKey(&key, list, name, save);
    if (NT_SUCCESS(status) && save) status = WhSetValue(key, L"Level", REG_BINARY, level, bytes);
    else if (!save) {
        if (NT_SUCCESS(status)) status = WhQueryValue(key, L"Level", &type, saved, &bytes);
        if (status == STATUS_OBJECT_NAME_NOT_FOUND) {      /* none saved: full */
            level[0] = level[1] = 0xffffffffUL;
            level[2] = 0;
            status = STATUS_SUCCESS;
        } else if (NT_SUCCESS(status) && type == REG_BINARY && bytes == sizeof(saved) &&
                   !(saved[2] & ~(WH_MIXER_MUTE_MASTER | WH_MIXER_MUTE_WAVE))) WhCopy(level, saved, sizeof(saved));
        else if (NT_SUCCESS(status) || status == STATUS_BUFFER_OVERFLOW || status == STATUS_BUFFER_TOO_SMALL) {
            /* A level was saved, and which is not known: silent, until the
             * user sets one, which also replaces the value. */
            WhLog("host: a saved audio level is not valid, 0 used: %S\n", name);
            level[0] = level[1] = level[2] = 0;
            status = STATUS_SUCCESS;
        }
        /* One that cannot be read is an error, never taken for none. */
    }
    if (key) ZwClose(key);
    if (list) ZwClose(list);
    ZwClose(root);
    return status;
}

/* Caller holds the lock. */
static AUDIO_OUTPUT *findOutput(ULONG number, ULONG pin)
{
    AUDIO_OUTPUT *o = outputs;
    while (o && (o->Interface != number || o->Pin != pin)) o = o->Next;
    return o;
}

static NTSTATUS pinValue(PFILE_OBJECT file, ULONG pin, ULONG id, PVOID out, ULONG bytes)
{
    PDEVICE_OBJECT device = IoGetRelatedDeviceObject(file);
    PIO_STACK_LOCATION stack;
    KSP_PIN property;
    NTSTATUS status;
    PIRP irp = IoAllocateIrp(device->StackSize, FALSE);
    if (!irp) return STATUS_INSUFFICIENT_RESOURCES;
    WhZero(&property, sizeof(property));
    property.Property.Set = KSPROPSETID_Pin;
    property.Property.Id = id;
    property.Property.Flags = KSPROPERTY_TYPE_GET;
    property.PinId = pin;
    WhZero(out, bytes);
    irp->RequestorMode = KernelMode;
    irp->UserBuffer = out;
    stack = IoGetNextIrpStackLocation(irp);
    stack->MajorFunction = IRP_MJ_DEVICE_CONTROL;
    stack->FileObject = file;
    stack->Parameters.DeviceIoControl.IoControlCode = IOCTL_KS_PROPERTY;
    stack->Parameters.DeviceIoControl.InputBufferLength = sizeof(property);
    stack->Parameters.DeviceIoControl.OutputBufferLength = bytes;
    stack->Parameters.DeviceIoControl.Type3InputBuffer = &property;
    status = WhCallSync(device, irp);
    IoFreeIrp(irp);
    return status;
}

/* Asks the filter itself whether the pin is there and plays audio, as
 * WDMWAVE.DLL chooses its outputs (enumerate there). */
#define PIN_RANGES 2048
static NTSTATUS checkRenderPin(ULONG number, ULONG pin)
{
    WCHAR text[40] = L"\\DosDevices\\WDMIF";
    UNICODE_STRING name;
    OBJECT_ATTRIBUTES attributes;
    IO_STATUS_BLOCK io;
    HANDLE filter;
    PFILE_OBJECT file;
    ULONG flow, communication;
    NTSTATUS status;
    KSMULTIPLE_ITEM *ranges;
    const KSDATARANGE_AUDIO *first;
    WhWcsAppendDec(text, number, 40);
    RtlInitUnicodeString(&name, text);
    InitializeObjectAttributes(&attributes, &name, OBJ_CASE_INSENSITIVE, NULL, NULL);
    status = ZwCreateFile(&filter, GENERIC_READ | GENERIC_WRITE, &attributes, &io, NULL, FILE_ATTRIBUTE_NORMAL,
                          FILE_SHARE_READ | FILE_SHARE_WRITE, FILE_OPEN, 0, NULL, 0);
    if (!NT_SUCCESS(status)) return status;
    status = ObReferenceObjectByHandle(filter, 0, *IoFileObjectType, KernelMode, (PVOID *)&file, NULL);
    if (NT_SUCCESS(status)) {
        status = pinValue(file, pin, KSPROPERTY_PIN_DATAFLOW, &flow, sizeof(flow));
        if (NT_SUCCESS(status)) status = pinValue(file, pin, KSPROPERTY_PIN_COMMUNICATION, &communication, sizeof(communication));
        if (NT_SUCCESS(status) && (flow != KSPIN_DATAFLOW_IN ||
                                   (communication != KSPIN_COMMUNICATION_SINK && communication != KSPIN_COMMUNICATION_BOTH)))
            status = STATUS_INVALID_PARAMETER;
        if (NT_SUCCESS(status)) {
            ranges = WhAlloc(NonPagedPool, PIN_RANGES);
            status = ranges ? pinValue(file, pin, KSPROPERTY_PIN_DATARANGES, ranges, PIN_RANGES) : STATUS_INSUFFICIENT_RESOURCES;
            first = (const KSDATARANGE_AUDIO *)(ranges + 1);
            if (NT_SUCCESS(status) && (!ranges->Count || first->DataRange.FormatSize < sizeof(*first) ||
                                       !PcGuidEqual(&first->DataRange.MajorFormat, &KSDATAFORMAT_TYPE_AUDIO)))
                status = STATUS_INVALID_PARAMETER;
            WhFree(ranges);
        }
        ObDereferenceObject(file);
    }
    ZwClose(filter);
    return status;
}

typedef struct { ULONG Interface, Pin; } LOAD_REQUEST;

/* The key's name, of an enabled wave filter. */
static NTSTATUS outputName(const LOAD_REQUEST *r, PWCHAR name)
{
    NTSTATUS status = WhInterfaceLevelName(r->Interface, name, AUDIO_NAME - 11);
    if (!NT_SUCCESS(status)) return status;
    WhWcsAppend(name, L"#", AUDIO_NAME);
    WhWcsAppendDec(name, r->Pin, AUDIO_NAME);
    return status;
}

/* Under the interface lock: the levels of a key, read when first needed. */
static NTSTATUS needLevels(PWCHAR text, AUDIO_LEVELS **out)
{
    UNICODE_STRING name;
    AUDIO_LEVELS *l;
    NTSTATUS status;
    KIRQL old;
    RtlInitUnicodeString(&name, text);
    for (l = levels; l && !RtlEqualUnicodeString(&l->Name, &name, TRUE); l = l->Next) ;
    if (!l) {
        l = WhAlloc(NonPagedPool, sizeof(*l) + name.Length + sizeof(WCHAR));
        if (!l) return STATUS_INSUFFICIENT_RESOURCES;
        WhZero(l, sizeof(*l));
        status = levelRegistry(text, l->Level, FALSE);
        if (!NT_SUCCESS(status)) {
            WhFree(l);
            return status;
        }
        l->Name.Buffer = (PWCHAR)(l + 1);
        l->Name.Length = name.Length;
        l->Name.MaximumLength = (USHORT)(name.Length + sizeof(WCHAR));
        WhCopy(l->Name.Buffer, text, l->Name.MaximumLength);
        KeAcquireSpinLock(&audioLock, &old);
        l->Next = levels;
        levels = l;
        KeReleaseSpinLock(&audioLock, old);
    }
    *out = l;
    return STATUS_SUCCESS;
}

/* Finds an output's levels, in the system process. The interface lock keeps
 * its device from being retired before it is entered. */
static NTSTATUS loadOutput(PVOID context)
{
    const LOAD_REQUEST *r = context;
    PWCHAR name = WhAlloc(PagedPool, AUDIO_NAME * sizeof(WCHAR));
    AUDIO_OUTPUT *o = WhAlloc(NonPagedPool, sizeof(*o));
    NTSTATUS status = name && o ? outputName(r, name) : STATUS_INSUFFICIENT_RESOURCES;
    KIRQL old;
    ULONG seen, tries;
    /* The pin is asked for outside the lock. An interface disabled since, or
     * given to another device, is asked again. */
    for (tries = 0; NT_SUCCESS(status); ++tries) {
        seen = retirals;
        status = checkRenderPin(r->Interface, r->Pin);
        if (NT_SUCCESS(status)) status = WhInterfaceLockAcquire();
        if (!NT_SUCCESS(status) || seen == retirals) break;
        WhInterfaceLockRelease();
        status = tries < 4 ? outputName(r, name) : STATUS_UNSUCCESSFUL;
    }
    if (NT_SUCCESS(status)) {
        status = outputName(r, name);
        if (NT_SUCCESS(status)) status = needLevels(name, &o->Levels);
        if (NT_SUCCESS(status)) {
            o->Interface = r->Interface;
            o->Pin = r->Pin;
            KeAcquireSpinLock(&audioLock, &old);
            if (!findOutput(r->Interface, r->Pin)) {
                o->Next = outputs;
                outputs = o;
                o = NULL;
            }
            KeReleaseSpinLock(&audioLock, old);
        }
        WhInterfaceLockRelease();
    }
    WhFree(o);
    WhFree(name);
    return status;
}

/* An output's levels, with the lock held on success. Its first request finds
 * them; an interface that is none, or not enabled, is refused. */
static NTSTATUS lockOutput(ULONG number, ULONG pin, AUDIO_LEVELS **l, KIRQL *old)
{
    LOAD_REQUEST r;
    AUDIO_OUTPUT *o;
    NTSTATUS status;
    ULONG tries;
    if (pin > 255) return STATUS_INVALID_PARAMETER;
    r.Interface = number;
    r.Pin = pin;
    for (tries = 0; tries < 2; ++tries) {
        KeAcquireSpinLock(&audioLock, old);
        o = findOutput(number, pin);
        if (o) {
            *l = o->Levels;
            return STATUS_SUCCESS;
        }
        KeReleaseSpinLock(&audioLock, *old);
        status = tries ? STATUS_INVALID_PARAMETER : WhRunInSystem(loadOutput, &r);       /* or retired again since */
        if (!NT_SUCCESS(status)) return status == STATUS_INSUFFICIENT_RESOURCES ? status : STATUS_INVALID_PARAMETER;
    }
    return STATUS_INVALID_PARAMETER;
}

/* hpnp.c, under the interface lock: the interface is disabled, names another
 * device from now on or is gone with its own. Its levels stay. */
VOID WhAudioRetire(ULONG number)
{
    AUDIO_OUTPUT **link = &outputs, *o;
    KIRQL old;
    ++retirals;
    KeAcquireSpinLock(&audioLock, &old);
    while ((o = *link) != NULL)
        if (o->Interface == number) {
            *link = o->Next;
            WhFree(o);
        } else link = &o->Next;
    KeReleaseSpinLock(&audioLock, old);
}

/* Writes the changed levels, one after another, until none is left. */
static VOID NTAPI saveLevels(PVOID context)
{
    ULONG level[3];
    AUDIO_LEVELS *l;
    KIRQL old;
    (void)context;
    for (;;) {
        KeAcquireSpinLock(&audioLock, &old);
        for (l = levels; l && !l->Dirty; l = l->Next) ;
        if (!l) saveQueued = FALSE;
        else {
            l->Dirty = FALSE;
            WhCopy(level, l->Level, sizeof(level));
        }
        KeReleaseSpinLock(&audioLock, old);
        if (!l) return;
        /* They stay in force; the next change is saved again. */
        if (!NT_SUCCESS(levelRegistry(l->Name.Buffer, level, TRUE))) WhLog("host: audio levels not saved: %S\n", l->Name.Buffer);
    }
}

/* Caller holds the lock. */
static VOID saveSoon(AUDIO_LEVELS *l)
{
    l->Dirty = TRUE;
    if (saveQueued) return;
    saveQueued = TRUE;
    ExInitializeWorkItem(&saveWork, saveLevels, NULL);
    ExQueueWorkItem(&saveWork, DelayedWorkQueue);
}

/* --------------------------------------------------------------- waiting */

static VOID NTAPI cancelWait(PDEVICE_OBJECT device, PIRP irp)
{
    KIRQL old;
    (void)device;
    IoReleaseCancelSpinLock(irp->CancelIrql);
    KeAcquireSpinLock(&audioLock, &old);
    RemoveEntryList(&irp->Tail.Overlay.ListEntry);
    --waitCount;
    KeReleaseSpinLock(&audioLock, old);
    irp->IoStatus.Status = STATUS_CANCELLED;
    irp->IoStatus.Information = 0;
    IoCompleteRequest(irp, IO_NO_INCREMENT);
}

/* Caller holds the lock. Moves the waiting requests of a file, or all, to
 * done; one that is being cancelled is left to its cancel routine. */
static VOID takeWaits(PFILE_OBJECT file, LIST_ENTRY *done)
{
    LIST_ENTRY *e = waits.Flink;
    KIRQL cancel;
    IoAcquireCancelSpinLock(&cancel);
    while (e != &waits) {
        PIRP irp = CONTAINING_RECORD(e, IRP, Tail.Overlay.ListEntry);
        e = e->Flink;
        if (file && IoGetCurrentIrpStackLocation(irp)->FileObject != file) continue;
        if (!IoSetCancelRoutine(irp, NULL)) continue;
        RemoveEntryList(&irp->Tail.Overlay.ListEntry);
        --waitCount;
        InsertTailList(done, &irp->Tail.Overlay.ListEntry);
    }
    IoReleaseCancelSpinLock(cancel);
}

static VOID finishWaits(LIST_ENTRY *done, NTSTATUS status, ULONG now)
{
    while (!IsListEmpty(done)) {
        LIST_ENTRY *e;
        PIRP irp;
        e = RemoveHeadList(done);
        irp = CONTAINING_RECORD(e, IRP, Tail.Overlay.ListEntry);
        if (NT_SUCCESS(status)) ((WH_MIXER_WAIT *)irp->AssociatedIrp.SystemBuffer)->Generation = now;
        irp->IoStatus.Status = status;
        irp->IoStatus.Information = NT_SUCCESS(status) ? sizeof(WH_MIXER_WAIT) : 0;
        IoCompleteRequest(irp, IO_NO_INCREMENT);
    }
}

/* Caller holds the lock. */
static VOID changed(LIST_ENTRY *done)
{
    if (!++generation) ++generation;
    takeWaits(NULL, done);
}

/* A request that was in dispatch when its file was cleaned up must leave
 * nothing behind: WhAudioCleanup marks the file under the lock. */
static BOOLEAN cleaned(PFILE_OBJECT file) { return file && file->FsContext2 == &waits; }

static NTSTATUS waitChange(PIRP irp)
{
    ULONG known = ((WH_MIXER_WAIT *)irp->AssociatedIrp.SystemBuffer)->Generation;
    NTSTATUS status = STATUS_SUCCESS;
    BOOLEAN pending = FALSE;
    KIRQL old;
    KeAcquireSpinLock(&audioLock, &old);
    if (cleaned(IoGetCurrentIrpStackLocation(irp)->FileObject)) status = STATUS_CANCELLED;
    else if (known != generation) ((WH_MIXER_WAIT *)irp->AssociatedIrp.SystemBuffer)->Generation = generation;
    else if (waitCount >= AUDIO_WAITS) status = STATUS_INSUFFICIENT_RESOURCES;
    else {
        IoMarkIrpPending(irp);
        InsertTailList(&waits, &irp->Tail.Overlay.ListEntry);
        ++waitCount;
        (void)IoSetCancelRoutine(irp, cancelWait);
        pending = TRUE;
        /* Cancelled before the routine was set: IoCancelIrp did not call it. */
        if (irp->Cancel && IoSetCancelRoutine(irp, NULL)) {
            RemoveEntryList(&irp->Tail.Overlay.ListEntry);
            --waitCount;
            KeReleaseSpinLock(&audioLock, old);
            irp->IoStatus.Status = STATUS_CANCELLED;
            irp->IoStatus.Information = 0;
            IoCompleteRequest(irp, IO_NO_INCREMENT);
            return STATUS_PENDING;
        }
    }
    KeReleaseSpinLock(&audioLock, old);
    if (pending) return STATUS_PENDING;
    if (NT_SUCCESS(status)) irp->IoStatus.Information = sizeof(WH_MIXER_WAIT);
    return status;
}

/* -------------------------------------------------------------- requests */

/* Caller holds the lock. */
static VOID stateOf(const AUDIO_LEVELS *o, WH_MIXER_STATE *s)
{
    s->Version = WH_MIXER_VERSION;
    s->Generation = generation;
    s->Master = o->Level[0];
    s->Wave = o->Level[1];
    s->Mute = o->Level[2];
    s->Active = o->Active;
    s->Changes = o->Changes;
}

/* Caller holds the lock. */
static NTSTATUS addStream(AUDIO_LEVELS *o, PFILE_OBJECT file, LIST_ENTRY *done)
{
    ULONG i, free = AUDIO_STREAMS;
    if (cleaned(file)) return STATUS_CANCELLED;
    for (i = 0; i < AUDIO_STREAMS; ++i) {
        if (streams[i].File == file) return STATUS_INVALID_DEVICE_REQUEST;
        if (!streams[i].File) free = i;
    }
    if (free == AUDIO_STREAMS) return STATUS_INSUFFICIENT_RESOURCES;
    streams[free].File = file;
    streams[free].Levels = o;
    if (!o->Active++) {
        ++o->Changes;
        changed(done);
    }
    return STATUS_SUCCESS;
}

static NTSTATUS setLevel(const WH_MIXER_SET *set, PFILE_OBJECT file, WH_MIXER_STATE *state)
{
    ULONG level = set->Line - 1, mute = set->Line == WH_MIXER_LINE_MASTER ? WH_MIXER_MUTE_MASTER : WH_MIXER_MUTE_WAVE, next[2], now;
    AUDIO_LEVELS *o;
    LIST_ENTRY done;
    NTSTATUS status;
    KIRQL old;
    if (set->Line < WH_MIXER_LINE_MASTER || set->Line > WH_MIXER_LINE_STREAM ||
        (set->Mask & ~(WH_MIXER_MASK_VOLUME | WH_MIXER_MASK_MUTE)) || !file) return STATUS_INVALID_PARAMETER;
    status = lockOutput(set->Interface, set->Pin, &o, &old);
    if (!NT_SUCCESS(status)) return status;
    InitializeListHead(&done);
    if (set->Line == WH_MIXER_LINE_STREAM) status = addStream(o, file, &done);
    else {
        next[0] = set->Mask & WH_MIXER_MASK_VOLUME ? set->Volume : o->Level[level];
        next[1] = !(set->Mask & WH_MIXER_MASK_MUTE) ? o->Level[2] : set->Mute ? o->Level[2] | mute : o->Level[2] & ~mute;
        if (next[0] != o->Level[level] || next[1] != o->Level[2]) {
            o->Level[level] = next[0];
            o->Level[2] = next[1];
            changed(&done);
            saveSoon(o);
        }
    }
    stateOf(o, state);
    now = generation;
    KeReleaseSpinLock(&audioLock, old);
    finishWaits(&done, STATUS_SUCCESS, now);
    return status;
}

/* The control device's audio requests. FALSE: another's. A request that is
 * pending has *status STATUS_PENDING and is no more the caller's. */
BOOLEAN WhAudioControl(PIRP irp, PIO_STACK_LOCATION s, NTSTATUS *status)
{
    PVOID buffer = irp->AssociatedIrp.SystemBuffer;
    ULONG in = s->Parameters.DeviceIoControl.InputBufferLength, out = s->Parameters.DeviceIoControl.OutputBufferLength;
    union { WH_MIXER_ENDPOINT Endpoint; WH_MIXER_SET Set; } request;
    WH_MIXER_STATE state;
    AUDIO_LEVELS *output;
    KIRQL old;
    irp->IoStatus.Information = 0;
    *status = STATUS_INVALID_PARAMETER;
    switch (s->Parameters.DeviceIoControl.IoControlCode) {
    case WH_IOCTL_AUDIO_POLICY:
        if (in || out < sizeof(WhAudioPolicy) || !buffer) return TRUE;
        WhCopy(buffer, &WhAudioPolicy, sizeof(WhAudioPolicy));
        irp->IoStatus.Information = sizeof(WhAudioPolicy);
        *status = STATUS_SUCCESS;
        return TRUE;
    case WH_IOCTL_MIXER_GET:
        if (in != sizeof(request.Endpoint) || out < sizeof(state)) return TRUE;
        request.Endpoint = *(WH_MIXER_ENDPOINT *)buffer;
        *status = lockOutput(request.Endpoint.Interface, request.Endpoint.Pin, &output, &old);
        if (!NT_SUCCESS(*status)) return TRUE;
        stateOf(output, &state);
        KeReleaseSpinLock(&audioLock, old);
        break;
    case WH_IOCTL_MIXER_SET:
        if (in != sizeof(request.Set) || out < sizeof(state)) return TRUE;
        request.Set = *(WH_MIXER_SET *)buffer;
        *status = setLevel(&request.Set, s->FileObject, &state);
        if (!NT_SUCCESS(*status)) return TRUE;
        break;
    case WH_IOCTL_MIXER_WAIT:
        if (in != sizeof(WH_MIXER_WAIT) || out < sizeof(WH_MIXER_WAIT)) return TRUE;
        *status = waitChange(irp);
        return TRUE;
    default:
        return FALSE;
    }
    WhCopy(buffer, &state, sizeof(state));
    irp->IoStatus.Information = sizeof(state);
    return TRUE;
}

/* The last handle of a control file is closed: its wait ends, and so does
 * its stream, also when its process ended without a word. */
VOID WhAudioCleanup(PFILE_OBJECT file)
{
    LIST_ENTRY own, done;
    ULONG i, now;
    KIRQL old;
    if (!file) return;
    InitializeListHead(&own);
    InitializeListHead(&done);
    KeAcquireSpinLock(&audioLock, &old);
    file->FsContext2 = &waits;
    takeWaits(file, &own);
    for (i = 0; i < AUDIO_STREAMS; ++i)
        if (streams[i].File == file) {
            AUDIO_LEVELS *o = streams[i].Levels;
            streams[i].File = NULL;
            if (!--o->Active) {
                ++o->Changes;
                changed(&done);
            }
        }
    now = generation;
    KeReleaseSpinLock(&audioLock, old);
    finishWaits(&own, STATUS_CANCELLED, 0);
    finishWaits(&done, STATUS_SUCCESS, now);
}
