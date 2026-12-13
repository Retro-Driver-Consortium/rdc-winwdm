/* Timer routing for an adopted NDIS image.
 * XP DDK ndis.h: NDIS_TIMER_FUNCTION and NdisSetTimerEx.
 * Network DDK: NdisMSetTimer, NdisMCancelTimer and NdisMSetPeriodicTimer.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
typedef VOID (WK51_API *WK51_TIMER_FN)(PVOID, PVOID, PVOID, PVOID);
typedef struct WK51_TIMER {
    struct WK51_TIMER *Next;
    WKN_MINIPORT_TIMER *Key;
    WKN_NDIS_TIMER Native;
    KEVENT NativeIdle;
    WK51_ADAPTER *Adapter;
    WK51_TIMER_FN Function;
    PVOID DefaultContext, Context;
    unsigned Started;
    unsigned Delay, Generation, NativeGeneration;
    BOOLEAN Armed, NativeArmed, Periodic, HaltCancelled;
} WK51_TIMER;
static WK51_TIMER *timers;
static PVOID nativeMiniportDpc[2];

static WK51_TIMER *findTimer(WKN_NDIS_TIMER *key)
{
    WK51_TIMER *t;
    for (t = timers; t; t = t->Next)
        if ((WKN_NDIS_TIMER *)t->Key == key) return t;
    return NULL;
}

static BOOLEAN timerLive(WK51_TIMER *t)
{
    return (BOOLEAN)(t->Adapter->State == LIVE || t->Adapter->State == INITIALIZING);
}

/* Native timer operations queue work and never call the client inline.
 * Serialize them with admission so a queued callback from an older arm
 * cannot consume the newer arm's context. */
static VOID armTimer(WK51_TIMER *t, unsigned delay)
{
    t->NativeArmed = TRUE;
    t->NativeGeneration = t->Generation;
    KeClearEvent(&t->NativeIdle);
    NdisSetTimer(&t->Native, delay);
}

static BOOLEAN cancelNativeTimer(WK51_TIMER *t)
{
    BOOLEAN cancelled = FALSE;
    if (t->NativeArmed) {
        NdisCancelTimer(&t->Native, &cancelled);
        if (cancelled) {
            t->NativeArmed = FALSE;
            KeSetEvent(&t->NativeIdle, 0, FALSE);
        }
    }
    return cancelled;
}

static VOID WK51_API timerCallback(PVOID s1, PVOID contextRecord, PVOID s2, PVOID s3)
{
    WK51_TIMER *t = contextRecord;
    WK51_ADAPTER *a = NULL;
    WK51_TIMER_FN function = NULL;
    PVOID context = NULL;
    ULONG now;
    unsigned elapsed;
    KIRQL old;
    KeAcquireSpinLock(&lock, &old);
    if (t->NativeArmed) {
        NdisGetSystemUpTime(&now);
        elapsed = (unsigned)now - t->Started;
        t->NativeArmed = FALSE;
        if (t->NativeGeneration != t->Generation || !t->Armed || !timerLive(t)) {
            if (t->Armed && timerLive(t))
                armTimer(t, elapsed >= t->Delay ? 0 : t->Delay - elapsed);
        } else {
            /* Use one-shot arms even for periodic registrations. A native
             * periodic timer can have both a future interval and an old DPC,
             * so a successful cancel would not identify the queued arm. */
            if (t->Periodic) {
                unsigned position = elapsed % t->Delay;
                t->Started = (unsigned)now - position;
                armTimer(t, t->Delay - position);
            } else t->Armed = FALSE;
#ifdef WK51_MDL_TRANSLATION
            if (t->Adapter->NativeSendComplete) reconcileMdlSlots(t->Adapter);
            if (!t->Adapter->SlotsLost)
#endif
            {
                a = t->Adapter;
                ++a->Calls;
                ++a->Refs;
                KeClearEvent(&a->Idle);
                function = t->Function;
                context = t->Context;
            }
        }
        if (!t->NativeArmed) KeSetEvent(&t->NativeIdle, 0, FALSE);
    }
    KeReleaseSpinLock(&lock, old);
    if (function) {
        function(s1, context, s2, s3);
        drop(a, 1);
    }
}

VOID WK51_API Wk51InitializeTimer(WKN_MINIPORT_TIMER *key, PVOID handle, PVOID function, PVOID context)
{
    WK51_ADAPTER *a;
    WK51_TIMER *t;
    KIRQL old;
    int admitted, deserialized = 0;
    a = take(handle, 1, 0, &admitted);
    if (a) {
        KeAcquireSpinLock(&lock, &old);
        deserialized = (a->Attributes & WK51_DESERIALIZE) != 0;
        KeReleaseSpinLock(&lock, old);
    }
    /* Serialized miniports need the adapter lock taken by NDIS's DPC. */
    t = admitted && deserialized ? ExAllocatePoolWithTag(NonPagedPool, sizeof(*t), WK51_TAG) : NULL;
    if (!t) {
#ifdef WK51_MDL_TRANSLATION
        initializeMdlTimer(key, handle, function, context);
#else
        NdisMInitializeTimer(key, handle, function, context);
#endif
        KeAcquireSpinLock(&lock, &old);
        nativeMiniportDpc[deserialized] = key->Dpc.DeferredRoutine;
        KeReleaseSpinLock(&lock, old);
    } else {
        zero(t, sizeof(*t));
        t->Key = key;
        t->Adapter = a;
        t->Function = (WK51_TIMER_FN)function;
        t->DefaultContext = context;
        /* The ordinary NDIS timer queues our DPC directly and does not
         * retain a native miniport pointer across halt. */
        KeInitializeEvent(&t->NativeIdle, NotificationEvent, TRUE);
        NdisInitializeTimer(&t->Native, (PVOID)timerCallback, t);
        KeAcquireSpinLock(&lock, &old);
        t->Next = timers;
        timers = t;
        KeReleaseSpinLock(&lock, old);
    }
#ifdef WK51_USB_DIAGNOSTIC
    DbgPrint("WKN51U timer init timer=%p callback=%p context=%p\n", key, function, context);
#endif
    if (a) drop(a, admitted);
}

static VOID setRoutedTimer(WKN_NDIS_TIMER *key, unsigned delay, PVOID context,
                           BOOLEAN extended, BOOLEAN periodic)
{
    WK51_TIMER *t;
    KIRQL old;
    ULONG now;
    KeAcquireSpinLock(&lock, &old);
    t = findTimer(key);
    if (t && timerLive(t)) {
        cancelNativeTimer(t);
        ++t->Generation;
        t->Armed = TRUE;
        t->Periodic = (BOOLEAN)(periodic && delay != 0);
        t->Context = extended ? context : t->DefaultContext;
        t->Delay = delay;
        NdisGetSystemUpTime(&now);
        t->Started = (unsigned)now;
        if (!t->NativeArmed) armTimer(t, delay);
    } else if (!t && extended) {
        PVOID routine = key->Dpc.DeferredRoutine;
        /* As in design record 0044, preserve the native miniport DPC's
         * own context. NDIS can use a different DPC for each mode. */
        if (routine && (routine == nativeMiniportDpc[0] || routine == nativeMiniportDpc[1])) {
            WKN_MINIPORT_TIMER *miniport = (WKN_MINIPORT_TIMER *)key;
#ifdef WK51_MDL_TRANSLATION
            if (miniport->MiniportTimerFunction == (PVOID)mdlTimer) {
                WK51_MDL_TIMER *entry = findMdlTimer(miniport, NULL);
                if (entry) entry->Context = context;
            } else
#endif
                miniport->MiniportTimerContext = context;
        } else key->Dpc.DeferredContext = context;
    }
    KeReleaseSpinLock(&lock, old);
    if (!t) {
#ifdef WK51_ROUTE_9X
        BOOLEAN cancelled;
        /* NDIS.VXD can drop a set while a time-out or zero-delay event
         * is pending. Use the native cancel for the corresponding setter. */
        if (periodic) NdisMCancelTimer((WKN_MINIPORT_TIMER *)key, &cancelled);
        else NdisCancelTimer(key, &cancelled);
#endif
        if (periodic) NdisMSetPeriodicTimer((WKN_MINIPORT_TIMER *)key, delay);
        else NdisSetTimer(key, delay);
    }
}

VOID WK51_API Wk51SetTimerEx(WKN_NDIS_TIMER *timer, unsigned ms, PVOID context)
{
    setRoutedTimer(timer, ms, context, TRUE, FALSE);
}

static VOID WK51_API setTimer(WKN_NDIS_TIMER *timer, unsigned ms)
{
#ifdef WK51_USB_DIAGNOSTIC
    DbgPrint("WKN51U timer set timer=%p ms=%u\n", timer, ms);
#endif
    setRoutedTimer(timer, ms, NULL, FALSE, FALSE);
}

static VOID WK51_API setPeriodicTimer(WKN_MINIPORT_TIMER *timer, unsigned ms)
{
    setRoutedTimer((WKN_NDIS_TIMER *)timer, ms, NULL, FALSE, TRUE);
}

static VOID cancelRoutedTimer(WKN_NDIS_TIMER *key, PBOOLEAN cancelled, BOOLEAN miniport)
{
    WK51_TIMER *t;
    KIRQL old;
    KeAcquireSpinLock(&lock, &old);
    t = findTimer(key);
    if (t) {
        BOOLEAN deferred = (BOOLEAN)(t->Armed && t->NativeGeneration != t->Generation);
        *cancelled = (BOOLEAN)(cancelNativeTimer(t) || deferred || t->HaltCancelled);
        t->HaltCancelled = FALSE;
        if (*cancelled) {
            t->Armed = FALSE;
            ++t->Generation;
        }
        /* FALSE also covers a one-shot that already expired but whose DPC
         * has yet to call the driver. Preserve that final delivery. */
        t->Periodic = FALSE;
    }
    KeReleaseSpinLock(&lock, old);
    if (!t) {
        if (miniport) NdisMCancelTimer((WKN_MINIPORT_TIMER *)key, cancelled);
        else NdisCancelTimer(key, cancelled);
    }
}

static VOID WK51_API cancelTimer(WKN_NDIS_TIMER *key, PBOOLEAN cancelled)
{
    cancelRoutedTimer(key, cancelled, FALSE);
}

static VOID WK51_API cancelMiniportTimer(WKN_MINIPORT_TIMER *key, PBOOLEAN cancelled)
{
    cancelRoutedTimer((WKN_NDIS_TIMER *)key, cancelled, TRUE);
}

/* Close client admission during halt. A failed native cancellation
 * leaves the shim's storage live until the queued DPC reaches the shim. */
static VOID stopTimers(WK51_ADAPTER *a)
{
    WK51_TIMER *t;
    KIRQL old;
    KeAcquireSpinLock(&lock, &old);
    for (t = timers; t; t = t->Next) {
        BOOLEAN deferred;
        if (t->Adapter != a) continue;
        deferred = (BOOLEAN)(t->Armed && t->NativeGeneration != t->Generation);
        t->HaltCancelled = (BOOLEAN)(cancelNativeTimer(t) || deferred);
        t->Armed = FALSE;
        ++t->Generation;
    }
    KeReleaseSpinLock(&lock, old);
}

static VOID freeTimers(WK51_ADAPTER *a)
{
    WK51_TIMER **link, *t, *retired = NULL;
    KIRQL old;
    KeAcquireSpinLock(&lock, &old);
    for (link = &timers; (t = *link) != NULL; ) {
        if (t->Adapter != a) {
            link = &t->Next;
            continue;
        }
        *link = t->Next;
        t->Next = retired;
        retired = t;
    }
    KeReleaseSpinLock(&lock, old);
    while ((t = retired) != NULL) {
        retired = t->Next;
        KeWaitForSingleObject(&t->NativeIdle, Executive, KernelMode, FALSE, NULL);
        ExFreePool(t);
    }
}
