/* WDM 6.00 service table and backend contracts (record 0083).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_WDM600_H
#define WINWDM_WDM600_H

#include "wdmrtl.h"

extern const WK_RTL_EXPORT Wk600Exports[];
extern const WK_RTL_EXPORT Wk95ReasonExports[];
extern const WK_RTL_EXPORT Wk600VersionExports[];
extern PVOID Wk600BadPointer;

/* Scheduler and I/O primitives supplied by the backend. */
PVOID Wk600LookupBase(const char *name);
VOID NTAPI Wk600FlushQueuedDpcs(VOID);
VOID Wk600InitLookaside(PVOID list, ULONG type, PVOID allocate, PVOID release,
                       SIZE_T size, ULONG tag, USHORT depth);
VOID Wk600EmptyLookaside(PVOID list);
/* The WDK pool allocation bits travel in GENERAL_LOOKASIDE_POOL.Type. */
#define WK_600_POOL_FAIL_NO_RAISE 8u
#define WK_600_POOL_RAISE 16u
#define WK_600_POOL_TYPE_MASK 0x127u
struct _KEVENT;
struct _FAST_MUTEX;
struct _WORK_QUEUE_ITEM;
VOID Wk600InitializeGate(struct _KEVENT *gate);
VOID FASTCALL Wk600AcquireMutex(struct _FAST_MUTEX *mutex);
VOID FASTCALL Wk600ReleaseMutex(struct _FAST_MUTEX *mutex);
BOOLEAN Wk600TryMutex(struct _FAST_MUTEX *mutex);
ULONG Wk600GuardedRegion(LONG change);
ULONG Wk600ReportedLevel(VOID);
ULONGLONG Wk600InterruptTime(VOID);
/* WDK 7.1 ntddk.h: x86 MAXIMUM_EXPANSION_SIZE is 60 KB minus half a page. */
#define WK_600_MAX_EXPANSION (60 * 1024 - 2048)
typedef VOID (NTAPI *WK_600_CALLOUT)(PVOID);
NTSTATUS Wk600ExpandStack(WK_600_CALLOUT routine, PVOID argument, SIZE_T bytes);
NTSTATUS Wk600ThreadActivity(PVOID previous, const VOID *next);
#ifndef WK_W600_98
ULONG Wk600CriticalRegion(LONG change);
BOOLEAN NTAPI Wk600NormalApcsDisabled(VOID);
ULONG Wk600IoSpaceActive(LARGE_INTEGER start, SIZE_T bytes);
#endif
VOID Wk600ReferenceObject(PVOID object);
VOID Wk600DereferenceObject(PVOID object);
/* Initialization and teardown are callable at any IRQL (wdm.h). */
ULONG Wk600WorkLock(VOID);
VOID Wk600WorkUnlock(ULONG token);
#ifndef WK_W600_98
VOID Wk600SignalWork(VOID);
BOOLEAN Wk600WorkerAvailable(VOID);
#endif
VOID Wk600QueueWorkItem(struct _WORK_QUEUE_ITEM *item, WORK_QUEUE_TYPE type);

#define WK_600_PROP_INT32 6u
#define WK_600_PROP_UINT32 7u
#define WK_600_PROP_GUID 13u
#define WK_600_PROP_BOOLEAN 17u
#define WK_600_PROP_STRING 18u
#define WK_600_PROP_STRING_LIST 0x2012u

#ifndef WK_W600_98
NTSTATUS Wk600InterfaceProperty(PUNICODE_STRING link, ULONG id, ULONG size,
    PVOID data, PULONG required);
#endif

typedef struct {
    ULONG Vector;
    KIRQL Irql;
    BOOLEAN Latched, Shared;
} WK_600_IRQ;
NTSTATUS Wk600InterruptLine(PDEVICE_OBJECT pdo, WK_600_IRQ *line);

/* WDK 7.1 wdm.h: processor number and callback layouts. The work routine
 * is stdcall on x86. The third argument is the caller's work item. */
typedef struct {
    USHORT Group;
    UCHAR Number, Reserved;
} WK_600_PROCESSOR_NUMBER;
typedef struct {
#ifdef _WIN64
    KAFFINITY Mask;
#else
    ULONG Mask;
#endif
    USHORT Group;
    USHORT Reserved[3];
} WK_600_GROUP_AFFINITY;

/* The variable-length relationship records of WDK 7.1 wdm.h.
 * Each array here holds the sole entry returned on this backend. */
typedef struct {
    ULONG Relationship, Size;
    union {
        struct {
            UCHAR Flags, Reserved[21];
            USHORT GroupCount;
            WK_600_GROUP_AFFINITY GroupMask;
        } Processor;
        struct {
            ULONG NodeNumber;
            UCHAR Reserved[20];
            WK_600_GROUP_AFFINITY GroupMask;
        } Node;
        struct {
            UCHAR Level, Associativity;
            USHORT LineSize;
            ULONG CacheSize, Type;
            UCHAR Reserved[20];
            WK_600_GROUP_AFFINITY GroupMask;
        } Cache;
        struct {
            USHORT MaximumGroupCount, ActiveGroupCount;
            UCHAR Reserved[20];
            UCHAR MaximumProcessorCount, ActiveProcessorCount, Padding[38];
#ifdef _WIN64
            KAFFINITY ActiveProcessorMask;
#else
            ULONG ActiveProcessorMask;
#endif
        } Group;
    } u;
} WK_600_RELATIONSHIP;

#ifdef WK_HOST_TEST
BOOLEAN Wk600TestCpuId(ULONG leaf, ULONG subleaf, ULONG registers[4]);
#endif

typedef VOID (NTAPI *WK_600_WORK_ROUTINE)(PVOID object, PVOID context, PVOID item);

#ifdef WK_W600_98
typedef struct WK_600_WORK_ITEM {
    const VOID *Cookie;
    WORK_QUEUE_ITEM Work;
    PVOID Object, Context;
    PIO_WORKITEM_ROUTINE Legacy;
    WK_600_WORK_ROUTINE Extended;
    PVOID Slot;                     /* image binding (record 0083, section 3.3) */
    PVOID Image;                    /* the driver image held while queued */
    BOOLEAN Allocated, Pending;
} WK_600_WORK_ITEM;

struct WK_XP_VERSION_FACTS;
const struct WK_XP_VERSION_FACTS *WkW600NativeVersion(VOID);
VOID Wk600InitWorkItem(WK_600_WORK_ITEM *item, PVOID object);
VOID WkW600UninitializeWorkItem(WK_600_WORK_ITEM *item);
BOOLEAN WkW600WorkPending(WK_600_WORK_ITEM *item);
BOOLEAN WkW600QueueExtendedWork(WK_600_WORK_ITEM *item, WK_600_WORK_ROUTINE routine,
    WORK_QUEUE_TYPE type, PVOID context);
#else
typedef VOID (NTAPI *WK_600_LEGACY_WORK_ROUTINE)(PDEVICE_OBJECT device, PVOID context);

typedef union WK_600_WORK_CALL {
    WK_600_WORK_ROUTINE Extended;
    WK_600_LEGACY_WORK_ROUTINE Legacy;
} WK_600_WORK_CALL;

typedef struct WK_600_WORK_ITEM {
    WORK_QUEUE_ITEM Work;
    PVOID Object;
    WK_600_WORK_CALL Call;
    PVOID Context;
    PVOID Hold;                     /* the routine's image, held while queued or running */
    BOOLEAN Queued, Legacy, Allocated;
} WK_600_WORK_ITEM;

PVOID Wk600LookupWorkItemOverride(const char *name);

/* An adopting stub keeps the image it mapped while a portable item whose
 * routine lies in it is queued or running (record 0088). The hold is taken
 * under Wk600WorkLock as the item is queued and released with no lock held,
 * at PASSIVE_LEVEL, after the routine returns. A stub answers a hold for every
 * routine while it has an adopted image listed (the image the routine lies
 * in, otherwise any of its images: the worker entry runs in the stub, which
 * that driver object keeps), and the item is refused when it answers NULL.
 * The release answers the object
 * whose reference the hold kept (the adopted driver object), or NULL: the
 * worker drops it last.
 *
 * Wk600RunWorkItem runs a queued item and answers the one reference the
 * worker still owes, the hold's object or, without a hold, the item's
 * object, having dropped the other itself while the hold's object kept the
 * stub's image. The entry given to Wk600SetImageHolds is the system worker's
 * routine: it calls Wk600RunWorkItem and drops the reference it answers from
 * code that does not return into the stub, as that drop may be the one that
 * unloads the stub (wk600nt.c, Wk600NtWorkEntry). NULL keeps the plain
 * entry, which drops it on return. */
typedef PVOID (*WK_600_HOLD_IMAGE)(PVOID routine);
typedef PVOID (*WK_600_RELEASE_IMAGE)(PVOID hold);
PVOID NTAPI Wk600RunWorkItem(PVOID parameter);
VOID Wk600SetImageHolds(WK_600_HOLD_IMAGE hold, WK_600_RELEASE_IMAGE release,
    PWORKER_THREAD_ROUTINE entry);

static __inline VOID Wk600InitWorkItem(WK_600_WORK_ITEM *item, PVOID object)
{
    item->Work.List.Flink = item->Work.List.Blink = NULL;
    item->Work.WorkerRoutine = NULL;
    item->Work.Parameter = item;
    item->Object = object;
    item->Call.Extended = NULL;
    item->Context = NULL;
    item->Hold = NULL;
    item->Queued = item->Legacy = item->Allocated = FALSE;
}
#endif

#endif
