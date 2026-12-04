/* AVStream private object and request ownership.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WK_AVSTREAM_PRIVATE_H
#define WK_AVSTREAM_PRIVATE_H

#define _KSDDK_
#ifdef WK_AVS_NATIVE
/* MSVC 6 rejects adding dllimport to the Windows 2000 DDK declarations.
 * Hide those declarations so the references below use WKW120's data IAT. */
#define ExEventObjectType WkDdkExEventObjectType
#define ExSemaphoreObjectType WkDdkExSemaphoreObjectType
#define IoFileObjectType WkDdkIoFileObjectType
#endif
#include "nt_legacy.h"
#ifdef WK_AVS_NATIVE
#undef ExEventObjectType
#undef ExSemaphoreObjectType
#undef IoFileObjectType
extern __declspec(dllimport) POBJECT_TYPE *ExEventObjectType;
extern __declspec(dllimport) POBJECT_TYPE *ExSemaphoreObjectType;
extern __declspec(dllimport) POBJECT_TYPE *IoFileObjectType;
#endif
#include <ks.h>
#include "ks_avstream.h"
#include "wkw120_private.h"

#ifdef WK_AVSTREAM_TRACE
void WhLog(const char *format, ...);
#define AVS_TRACE(args) WhLog args
#else
#define AVS_TRACE(args) ((void)0)
#endif

#if defined(WK_AVS_VMM) || defined(WK_AVS_NATIVE)
#undef KeAcquireSpinLock
#undef KeReleaseSpinLock
#define KeAcquireSpinLock(lock, old) (*(old) = KfAcquireSpinLock(lock))
#define KeReleaseSpinLock(lock, old) KfReleaseSpinLock(lock, old)
#endif

#ifdef WK_AVS_NATIVE
/* The DDK's fastcall WDM entry is in the shared supplement boot set. */
#undef IoCallDriver
#define IoCallDriver(device, irp) IofCallDriver(device, irp)
#endif

#if defined(WK_HOST) || defined(WK_AVS_EARLY_NT)
#undef KeRaiseIrql
#undef KeLowerIrql
NTHALAPI VOID NTAPI KeRaiseIrql(KIRQL level, PKIRQL previous);
NTHALAPI VOID NTAPI KeLowerIrql(KIRQL previous);
#endif

#define AVS_TAG 0x32535641UL
#define AVS_MAX_BUFFER 0x100000UL

typedef enum { AvsDevice = 1, AvsFactory, AvsFilter, AvsPin, AvsClock, AvsAllocator } AVS_TYPE;
typedef struct AVS_OBJECT AVS_OBJECT;
typedef struct AVS_REQUEST AVS_REQUEST;
typedef struct AVS_REGISTRATION AVS_REGISTRATION;
typedef struct AVS_STREAM AVS_STREAM;
typedef struct AVS_FRAME AVS_FRAME;
typedef struct AVS_ALLOCATION AVS_ALLOCATION;
typedef struct AVS_POINTER {
    KSSTREAM_POINTER Public;
    AVS_OBJECT *Pin;
    AVS_FRAME *Frame;
    LIST_ENTRY Link;
    PFNKSSTREAMPOINTER Cancel;
    ULONG InUsed, OutUsed;
    BOOLEAN Clone, Trailing, Locked, Notified, Notifying, Deleted;
    WORK_QUEUE_ITEM Release;
} AVS_POINTER;

struct AVS_OBJECT {
    union {
        KSDEVICE Device;
        KSFILTERFACTORY Factory;
        KSFILTER Filter;
        KSPIN Pin;
    } Public;
    ULONG Tag;
    AVS_TYPE Type;
    LONG Refs;
    KSPIN_LOCK RefLock;
    WORK_QUEUE_ITEM FreeWork;
    AVS_OBJECT *Parent;
    AVS_OBJECT *Device;
    AVS_OBJECT *Filter;
    LIST_ENTRY Link;
    LIST_ENTRY Children;
    LIST_ENTRY FilterInstances;
    LIST_ENTRY FilterLink;
    LIST_ENTRY Bag;
    LIST_ENTRY Events;
    KSPIN_LOCK EventLock;
    KMUTEX Control;
    KMUTEX Processing;
    KMUTEX BagLock;
    LIST_ENTRY BagItems;
    PFILE_OBJECT File;
    BOOLEAN Cleaning;
    BOOLEAN Linked;
    BOOLEAN Created;
    BOOLEAN Connected;
    BOOLEAN Enabled;
    KSPIN_LOCK RemovalLock;
    BOOLEAN Removing;
    BOOLEAN Starting;
    BOOLEAN Quiescing, Surprise, QueryStop, QueryRemove;
    BOOLEAN RundownSeen;
    ULONG ProcessingCalls, Creates, Controls;
    KEVENT ProcessingIdle, CreateIdle, ControlIdle, StartIdle;
    KMUTEX Transition;
    KSPIN_LOCK PowerLock;
    LIST_ENTRY PowerQueue;
    KEVENT PowerReady, PowerIdle, PassIdle;
    ULONG PassCalls;
    BOOLEAN PassClosed;
    BOOLEAN PowerExit, ProcessingOpen;
    BOOLEAN AddedDuringStart;
    BOOLEAN EventsClosed;
    ULONGLONG EventSequence;
    AVS_REQUEST *CloseReserve;
    AVS_REQUEST *DelayedClose;
    WORK_QUEUE_ITEM CloseWork;
    KEVENT Idle;
    KEVENT Unlinked;
    PVOID PinDescriptorStorage;
    KEVENT EventsIdle;
    ULONG EventCount;
    ULONG Active;
    LIST_ENTRY Requests;
    KSFILTER_DESCRIPTOR Descriptor;
    UNICODE_STRING Reference;
    PUNICODE_STRING Links;
    ULONG LinkCount;
    KSOBJECT_CREATE_ITEM CreateItem;
    PFNKSFILTERFACTORYPOWER Sleep;
    PFNKSFILTERFACTORYPOWER Wake;
    PKSPIN_CONNECT Connect;
    PFILE_OBJECT Peer;
    KSPIN_LOCK StreamLock;
    LIST_ENTRY StreamQueue;
    AVS_POINTER Leading, Trailing;
    KSGATE Gate;
    ULONG StreamBytes, StreamFrames, StreamProgress, StreamClones;
    BOOLEAN StreamCompleting, StreamDiscontinuity;
    PFNKSPINIRPCOMPLETION StreamCompletion;
    WORK_QUEUE_ITEM ProcessWork;
    BOOLEAN ProcessBusy, ProcessAgain;
    const KSALLOCATOR_DISPATCH *AllocatorDispatch;
    PVOID AllocatorContext;
    KSALLOCATOR_FRAMING AllocatorFraming;
    LIST_ENTRY AllocatorFrames;
    ULONG AllocatorCount, AllocatorBytes, AllocatorTotal;
    AVS_OBJECT *MasterClock;
    PFILE_OBJECT MasterClockFile;
    LONGLONG ClockBase, ClockStart;
    KSSTATE ClockState;
    BOOLEAN ClockClosed, ClockSelected, ClockPolling, ClockArming, ClockRearm;
    ULONG ClockCalls;
    KEVENT ClockIdle;
    KEVENT ClockArmIdle;
    KTIMER ClockTimer;
    KDPC ClockDpc;
};

typedef NTSTATUS (*AVS_FINISH)(AVS_REQUEST *, NTSTATUS);
struct AVS_REQUEST {
    LIST_ENTRY Link;
    WORK_QUEUE_ITEM Work;
    KSPIN_LOCK Lock;
    BOOLEAN Returned;
    BOOLEAN Completed;
    BOOLEAN CancelSent;
    BOOLEAN CancelRunning;
    BOOLEAN WorkQueued;
    BOOLEAN CancelArmed;
    PIRP Inner;
    PIRP Outer;
    AVS_OBJECT *Object;
    PFILE_OBJECT File;
    AVS_FINISH Finish;
    NTSTATUS RollbackStatus;
    PVOID Input;
    PVOID Output;
    ULONG OutLength;
    PMDL OutMdl;
    PVOID OutAddress;
    PVOID OutMap;
    AVS_REGISTRATION *Registration;
    AVS_STREAM *Stream;
    VOID (*Cancel)(AVS_REQUEST *);
    BOOLEAN StreamCompleting;
    BOOLEAN CreateRundown, ControlRundown;
};

PVOID WkAvsAlloc(ULONG size);
PVOID WkAvsTaggedAlloc(ULONG size, ULONG tag);
LONG WkAvsAdjustRef(PKSPIN_LOCK lock, PLONG refs, LONG delta);
VOID WkAvsFree(PVOID address);
VOID WkAvsLock(PKMUTEX mutex);
VOID WkAvsUnlock(PKMUTEX mutex);
BOOLEAN WkAvsArray(const VOID *base, ULONG count, ULONG stride, ULONG minimum);
BOOLEAN WkAvsGuid(const GUID *left, const GUID *right);
AVS_OBJECT *WkAvsObject(PVOID object);
AVS_OBJECT *WkAvsFromFile(PFILE_OBJECT file);
AVS_OBJECT *WkAvsFromIrp(PIRP irp);
AVS_REQUEST *WkAvsRequestFromIrp(PIRP irp);
VOID WkAvsReference(AVS_OBJECT *object);
VOID WkAvsDereference(AVS_OBJECT *object);
VOID WkAvsDrainBag(AVS_OBJECT *object);
AVS_REQUEST *WkAvsAllocateRequest(VOID);
VOID WkAvsFreeRequest(AVS_REQUEST *request);
VOID WkAvsBindRequest(AVS_REQUEST *, AVS_OBJECT *, PIRP, AVS_FINISH);
VOID WkAvsBindInternalClose(AVS_REQUEST *, AVS_OBJECT *, AVS_FINISH);
AVS_REQUEST *WkAvsNewRequest(AVS_OBJECT *, PIRP, AVS_FINISH);
NTSTATUS WkAvsReturnRequest(AVS_REQUEST *, NTSTATUS);
BOOLEAN WkAvsAdmit(AVS_REQUEST *);
BOOLEAN WkAvsDeviceReady(AVS_OBJECT *);
VOID WkAvsControlDone(AVS_OBJECT *);
VOID WkAvsCreateDone(AVS_OBJECT *);
NTSTATUS WkAvsCapture(AVS_REQUEST *);
#ifdef WK_AVS_NATIVE_TEST
NTSTATUS WkAvsTestNativeMap(PMDL, KPROCESSOR_MODE, LOCK_OPERATION, PVOID *);
NTSTATUS WkAvsTestNativeSemaphore(PVOID, KPRIORITY, LONG);
#endif
NTSTATUS WkAvsMap(PVOID, ULONG, KPROCESSOR_MODE, LOCK_OPERATION, PMDL *, PVOID *, PVOID *);
VOID WkAvsUnmap(PMDL, PVOID);
NTSTATUS WkAvsFinishControl(AVS_REQUEST *, NTSTATUS);
VOID WkAvsCancelRequests(AVS_OBJECT *);
VOID WkAvsCancelRequestsOfType(AVS_OBJECT *, BOOLEAN);
VOID WkAvsScheduleClose(AVS_OBJECT *);
BOOLEAN WkAvsArmCancel(AVS_REQUEST *);
NTSTATUS WkAvsUpdateCache(AVS_OBJECT *, const KSFILTER_DESCRIPTOR *);
VOID WkAvsRemoveEvents(AVS_OBJECT *object);
NTSTATUS WkAvsEventControl(AVS_REQUEST *request, ULONG code, PKSIDENTIFIER id,
                           const KSEVENT_SET *set, const KSEVENT_ITEM *item);
NTSTATUS WkAvsFinishEvent(AVS_REQUEST *request, NTSTATUS status);
NTSTATUS WkAvsAutomation(AVS_REQUEST *request);
NTSTATUS WkAvsStandard(AVS_REQUEST *request, PKSIDENTIFIER id);
BOOLEAN WkAvsGlobalPinQuery(PKSIDENTIFIER id);
NTSTATUS WkAvsReset(AVS_REQUEST *request);
const KSPIN_DESCRIPTOR_EX *WkAvsPinDescriptor(AVS_OBJECT *filter, ULONG id);
const KSNODE_DESCRIPTOR *WkAvsNodeDescriptor(AVS_OBJECT *filter, ULONG id);
const KSDATARANGE *WkAvsMatchFormat(const KSPIN_DESCRIPTOR *pin, const KSDATAFORMAT *format);
NTSTATUS WkAvsFormat(AVS_OBJECT *pin, PKSDATAFORMAT value, ULONG bytes, BOOLEAN commit);
NTSTATUS WkAvsCopyResult(PIRP irp, PVOID output, const VOID *value, ULONG size);
NTSTATUS WkAvsReserve(PIRP irp, PVOID output, ULONG size);
NTSTATUS WkAvsComplete(PIRP irp, NTSTATUS status);
VOID WkAvsInitStreaming(AVS_OBJECT *);
NTSTATUS WkAvsStreamIo(AVS_OBJECT *, PIRP, BOOLEAN);
VOID WkAvsFreeStream(AVS_REQUEST *);
VOID WkAvsStreamReady(AVS_OBJECT *);
VOID WkAvsStreamReturned(AVS_OBJECT *);
BOOLEAN WkAvsHasFrames(AVS_OBJECT *);
VOID WkAvsCancelStream(AVS_OBJECT *);
VOID WkAvsDrainProcessing(AVS_OBJECT *);
VOID WkAvsTriggerPin(AVS_OBJECT *);
NTSTATUS WkAvsGetFraming(AVS_REQUEST *);
NTSTATUS WkAvsPrepareStreaming(AVS_OBJECT *, KPROCESSOR_MODE);
NTSTATUS WkAvsInitializeAllocator(AVS_OBJECT *, const KSALLOCATOR_FRAMING *, KPROCESSOR_MODE);
VOID WkAvsCloseAllocator(AVS_OBJECT *);
NTSTATUS WkAvsAllocatorMethod(AVS_REQUEST *, PKSIDENTIFIER);
NTSTATUS WkAvsHoldAllocation(AVS_OBJECT *, PVOID, ULONG, AVS_ALLOCATION **);
VOID WkAvsDropAllocation(AVS_ALLOCATION *);
NTSTATUS WkAvsFrameLimits(AVS_OBJECT *, ULONG, PVOID, PULONG);
NTSTATUS WkAvsMasterClock(AVS_REQUEST *, BOOLEAN);
NTSTATUS WkAvsClockProperty(AVS_REQUEST *, ULONG);
VOID WkAvsClockState(AVS_OBJECT *, KSSTATE);
VOID WkAvsCloseClock(AVS_OBJECT *);
VOID WkAvsInitClock(AVS_OBJECT *);
VOID WkAvsClockSchedule(AVS_OBJECT *);
NTSTATUS WkAvsClockEvent(AVS_REQUEST *, PKSIDENTIFIER);
VOID WkAvsStampFrame(AVS_OBJECT *, PKSSTREAM_HEADER);

NTSTATUS NTAPI KsValidateConnectRequest(PIRP, ULONG, const KSPIN_DESCRIPTOR *, PKSPIN_CONNECT *);
NTSTATUS NTAPI KsPinPropertyHandler(PIRP, PKSPROPERTY, PVOID, ULONG, const KSPIN_DESCRIPTOR *);
NTSTATUS NTAPI KsTopologyPropertyHandler(PIRP, PKSPROPERTY, PVOID, const KSTOPOLOGY *);
VOID NTAPI KsCompletePendingRequest(PIRP irp);

#ifdef WK_HOST
PVOID WhResolveImport(const char *module, const char *name);
VOID NTAPI WhStreamProbeAndLock(PMDL, KPROCESSOR_MODE, LOCK_OPERATION);
#define AvsProbePages WhStreamProbeAndLock
#else
#define AvsProbePages MmProbeAndLockPages
#endif

#endif
