/* WDMHOST.SYS entry point: loads the WDM drivers listed under the service's
 * Drivers key, runs their entry points and starts their devices. */
#include "host.h"
#include "hkmdfroute.h"
#include "hcontrol.h"
#include "heventctl.h"
#include "h600pure.h"
#include "hpure.h"
#include "hmsihlpr.h"
#include "hxpframe.h"
#include "hshutdown.h"
#include "hsysthread.h"
#include "../include/wk_boot.h"
#include "../include/wkhostwait.h"
#include "../include/wkhostinv.h"
#include "../include/wkhostkey.h"
#include "../include/wkhoststor.h"

/* Set as the system shuts down: no hosted driver is loaded any more, and
 * no device a load left is started. */
volatile BOOLEAN WhShutdownBegun;

VOID WhXpVersionInit(VOID);
VOID WhXpIdentityInit(VOID);
#undef KeQueryTickCount
NTKERNELAPI VOID NTAPI KeQueryTickCount(PLARGE_INTEGER count);

#define WH_IOCTL_LOG CTL_CODE(FILE_DEVICE_UNKNOWN, 0x900, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define WH_IOCTL_STATUS CTL_CODE(FILE_DEVICE_UNKNOWN, 0x901, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define WH_IOCTL_SELFTEST CTL_CODE(FILE_DEVICE_UNKNOWN, 0x902, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define WH_IOCTL_USB CTL_CODE(FILE_DEVICE_UNKNOWN, 0x903, METHOD_BUFFERED, FILE_ANY_ACCESS)
/* The device tree (design record 0003): HOSTCTL tree, eject, restart, rescan, log /saved. */
#define WH_IOCTL_TREE CTL_CODE(FILE_DEVICE_UNKNOWN, 0x904, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define WH_IOCTL_SAVEDLOG CTL_CODE(FILE_DEVICE_UNKNOWN, 0x908, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define WH_IOCTL_LEVELS CTL_CODE(FILE_DEVICE_UNKNOWN, 0x909, METHOD_BUFFERED, FILE_ANY_ACCESS)
typedef char WhEventCodeHolds[(WH_IOCTL_EVENTS ==
    CTL_CODE(FILE_DEVICE_UNKNOWN, 0x910, METHOD_BUFFERED, FILE_READ_ACCESS)) ? 1 : -1];
typedef char WhEventLevelCodeHolds[(WH_IOCTL_EVENTS_LEVEL ==
    CTL_CODE(FILE_DEVICE_UNKNOWN, 0x911, METHOD_BUFFERED, FILE_WRITE_ACCESS)) ? 1 : -1];
#define WH_SAVED_LOG 16384
typedef char WhNodeCodesHold[(
    WH_IOCTL_REMOVE == CTL_CODE(FILE_DEVICE_UNKNOWN, 0x905, METHOD_BUFFERED, FILE_WRITE_ACCESS) &&
    WH_IOCTL_RESTART == CTL_CODE(FILE_DEVICE_UNKNOWN, 0x906, METHOD_BUFFERED, FILE_WRITE_ACCESS) &&
    WH_IOCTL_RESCAN == CTL_CODE(FILE_DEVICE_UNKNOWN, 0x907, METHOD_BUFFERED, FILE_WRITE_ACCESS)) ? 1 : -1];
typedef char WhInventoryCodeHolds[(WK_IOCTL_HOST_CONTROLLERS ==
    CTL_CODE(FILE_DEVICE_UNKNOWN, 0x90C, METHOD_BUFFERED, FILE_READ_ACCESS) &&
    WK_IOCTL_HOST_CONTROLLERS_V2 == CTL_CODE(FILE_DEVICE_UNKNOWN, 0x90D, METHOD_BUFFERED, FILE_READ_ACCESS)) ? 1 : -1];
typedef char WhNodeKeyCodeHolds[(WK_IOCTL_HOST_NODE_KEY ==
    CTL_CODE(FILE_DEVICE_UNKNOWN, 0x912, METHOD_BUFFERED, FILE_READ_ACCESS)) ? 1 : -1];
typedef char WhStorageUnitCodeHolds[(WK_IOCTL_HOST_STORAGE_UNIT_V1 ==
    CTL_CODE(FILE_DEVICE_UNKNOWN, 0x90E, METHOD_BUFFERED, FILE_ANY_ACCESS)) ? 1 : -1];
typedef char WhKmdfRegistryCodeHolds[(WH_IOCTL_KMDF_REGISTRY ==
    CTL_CODE(FILE_DEVICE_UNKNOWN, 0x90F, METHOD_BUFFERED, FILE_WRITE_ACCESS)) ? 1 : -1];
/* wk_boot.h writes its two codes out; held here to CTL_CODE. */
typedef char WhBootCodesHold[(WK_BOOT_IOCTL_IMAGE == CTL_CODE(FILE_DEVICE_UNKNOWN, 0x90A, METHOD_NEITHER, FILE_ANY_ACCESS) &&
                              WK_BOOT_IOCTL_HOST == CTL_CODE(FILE_DEVICE_UNKNOWN, 0x90B, METHOD_BUFFERED, FILE_ANY_ACCESS)) ? 1 : -1];
ULONG WhKernel2SelfTest(void);
VOID WhXpDebuggerInit(VOID);
void WhAffinityInit(void);
void WhWdm600Init(void);
ULONG WhWdmSelfTest(void);
ULONG WhWdm600SelfTest(void);
NTSTATUS WhWdmInit(VOID);
VOID WhWdmExit(VOID);
VOID WhShutdownEvents(VOID);
VOID WhIdleEnd(VOID);
VOID WhShutdownNotificationStatus(NTSTATUS status);

typedef NTSTATUS (NTAPI *WH_ENTRY)(PDRIVER_OBJECT, PUNICODE_STRING);
ULONG WhLogCopy(PCHAR buffer, ULONG capacity);

PDRIVER_OBJECT WhHostDriver;
UNICODE_STRING WhHostRegistryPath;
WH_DRIVER *WhDrivers;
ULONG WhNtVersion;
KSPIN_LOCK WhGlobalLock;
static PDEVICE_OBJECT control;
static volatile long shutdownClaimed;
static volatile ULONG eventLock;
static ULONG eventTickIncrement;

static ULONG hostEventTime(void)
{
    LARGE_INTEGER ticks;
    /* The DDK tick query is resident at any IRQL. The tick increment
     * (100 ns units) is constant and is read at driver entry. */
    KeQueryTickCount(&ticks);
    return (ULONG)((ULONGLONG)ticks.QuadPart * eventTickIncrement / 10000);
}

static void hostEventRestore(ULONG token)
{
    WkCcRestore(token & 0x00ffffffUL);
    if (token >> 24) KeLowerIrql((KIRQL)((token >> 24) - 1));
}

static int hostEventLock(ULONG *token)
{
    ULONG flags = WkCcSaveDisable();
    KIRQL irql = KeGetCurrentIrql();

    /* With IF already clear a local interrupt cannot preempt the holder.
     * Otherwise raise at low IRQL before masking interrupts for the lock. */
    if ((flags & 0x200UL) && irql < DISPATCH_LEVEL) {
        WkCcRestore(flags);
        KeRaiseIrql(DISPATCH_LEVEL, &irql);
        flags = WkCcSaveDisable() | (((ULONG)irql + 1) << 24);
    }
    /* A single XCHG is a bounded acquisition and works on a 386. */
    if (WK_XCHG(&eventLock, 1)) {
        hostEventRestore(flags);
        return 0;
    }
    *token = flags;
    return 1;
}

static void hostEventUnlock(ULONG token)
{
    WK_XCHG(&eventLock, 0);
    hostEventRestore(token);
}

static ULONG hostEventLoad(const volatile ULONG *value)
{
    return (ULONG)WK_LOAD(value);
}

static void hostEventStore(volatile ULONG *value, ULONG level)
{
    WK_STORE(value, level);
}

static void hostEventLost(volatile ULONG *value)
{
    (void)WhInterlockedFetchAdd((volatile LONG *)value, 1);
}

static void hostEventMirror(const char *line, ULONG bytes)
{
    ULONG flags = WkCcSaveDisable();
    while (bytes--) WkCcOutByte(0xe9, (UCHAR)*line++);
    WkCcRestore(flags);
}

/* The log as it stood at the early shutdown notice, kept in the registry
 * for HOSTCTL log /saved. */
static void saveLog(void)
{
    PCHAR text = WhAlloc(PagedPool, WH_SAVED_LOG);
    HANDLE key;
    ULONG n;
    if (!text) return;
    n = WhLogCopy(text, WH_SAVED_LOG);
    if (NT_SUCCESS(WhOpenKey(&key, NULL, WhHostRegistryPath.Buffer, FALSE))) {
        WhSetValue(key, L"SavedLog", REG_BINARY, text, n);
        ZwClose(key);
    }
    WhFree(text);
}

typedef struct {
    PVOID Buffer;
    ULONG Bytes;
} WH_SAVED_LOG_READ;

static NTSTATUS readSavedLog(PVOID context)
{
    WH_SAVED_LOG_READ *log = context;
    HANDLE key;
    ULONG type;
    NTSTATUS status = WhOpenKey(&key, NULL, WhHostRegistryPath.Buffer, FALSE);
    if (NT_SUCCESS(status)) {
        status = WhQueryValue(key, L"SavedLog", &type, log->Buffer, &log->Bytes);
        ZwClose(key);
    }
    return status;
}

static ULONG savedLog(PVOID buffer, ULONG capacity)
{
    WH_SAVED_LOG_READ log;
    log.Buffer = buffer;
    log.Bytes = capacity;
    return NT_SUCCESS(WhRunInSystem(readSavedLog, &log)) ? log.Bytes : 0;
}

static KEVENT hostNewLock;             /* loader admission or KMDF registry hold */
static PKTHREAD hostNewOwner;
static ULONG hostLockOutside;         /* under WhGlobalLock */

BOOLEAN WhHostOutsideBegin(void)
{
    KIRQL old;
    if (hostNewOwner != KeGetCurrentThread() && !WhPnpHeldByMe()) return FALSE;
    KeAcquireSpinLock(&WhGlobalLock, &old);
    ++hostLockOutside;
    KeReleaseSpinLock(&WhGlobalLock, old);
    return TRUE;
}

void WhHostOutsideEnd(BOOLEAN marked)
{
    KIRQL old;
    if (!marked) return;
    KeAcquireSpinLock(&WhGlobalLock, &old);
    --hostLockOutside;
    KeReleaseSpinLock(&WhGlobalLock, old);
}

BOOLEAN WhHostOutside(void)
{
    KIRQL old;
    BOOLEAN outside;
    KeAcquireSpinLock(&WhGlobalLock, &old);
    outside = (BOOLEAN)(hostLockOutside != 0);
    KeReleaseSpinLock(&WhGlobalLock, old);
    return outside;
}

NTSTATUS WhWaitForSingleObject(PVOID object, KWAIT_REASON reason, KPROCESSOR_MODE mode,
    BOOLEAN alertable, PLARGE_INTEGER timeout)
{
    NTSTATUS status;
    BOOLEAN marked = (!timeout || timeout->QuadPart) ? WhHostOutsideBegin() : FALSE;
    __try {
        status = KeWaitForSingleObject(object, reason, mode, alertable, timeout);
    } __finally {
        WhHostOutsideEnd(marked);
    }
    return status;
}

NTSTATUS WhWaitForHandle(WH_WAIT_HANDLE wait, HANDLE handle)
{
    NTSTATUS status;
    BOOLEAN marked = WhHostOutsideBegin();
    __try {
        status = wait(handle, FALSE, NULL);
    } __finally {
        WhHostOutsideEnd(marked);
    }
    return status;
}

NTSTATUS WhCallDriver(PDEVICE_OBJECT device, PIRP irp)
{
    NTSTATUS status;
    BOOLEAN marked = WhHostOutsideBegin();
    __try {
        status = IoCallDriver(device, irp);
    } __finally {
        WhHostOutsideEnd(marked);
    }
    return status;
}

void WhCompleteIrp(PIRP irp, CCHAR boost)
{
    BOOLEAN marked = WhHostOutsideBegin();
    __try {
        IoCompleteRequest(irp, boost);
    } __finally {
        WhHostOutsideEnd(marked);
    }
}

/* Recheck after each relative wait so a request that arrived before a
 * callback or wait was marked cannot stay blocked behind its caller.
 * Service requests can still take free admission during the interval. */
NTSTATUS WhWaitHostLock(PKEVENT event, BOOLEAN allowFree, BOOLEAN tryOnly)
{
    LARGE_INTEGER wait;
    BOOLEAN outside;
    NTSTATUS status;
    do {
        outside = WhHostOutside();
        if (outside && !allowFree) return STATUS_INVALID_DEVICE_STATE;
        wait.QuadPart = (outside || tryOnly) ? 0 : -WK_S64C(100000);
        status = WhWaitForSingleObject(event, Executive, KernelMode, FALSE, &wait);
    } while (status == STATUS_TIMEOUT && wait.QuadPart);
    return status == STATUS_TIMEOUT && outside ? STATUS_INVALID_DEVICE_STATE : status;
}

/* The System factory runs short steps. For a long action it only creates
 * the per-call worker and closes its handle. */
typedef NTSTATUS (NTAPI *CREATE_SYSTEM_THREAD)(PHANDLE, ACCESS_MASK,
    POBJECT_ATTRIBUTES, HANDLE, PCLIENT_ID, PKSTART_ROUTINE, PVOID);

typedef struct {
    ULONG Start;
    LONGLONG Interval;
} WH_SYSTEM_BOUND;

typedef struct _WH_SYSTEM_POST {
    LIST_ENTRY Link;
    WH_SYSTEM_STEP Routine;
    void (*Destroy)(struct _WH_SYSTEM_POST *);
    PVOID Argument;
    KEVENT Done;
    volatile LONG Parties;
} WH_SYSTEM_POST;

typedef struct _WH_SYSTEM_CALL {
    WH_SYSTEM_POST Post;
    KEVENT Ready, Done, Notify, Replied;
    WH_SYSTEM_ACTION Action, Notification;
    PVOID Context, Thread, NotifyContext;
    NTSTATUS CreateStatus, Status, Reply;
    WH_SYSTEM_BOUND Bound;
    BOOLEAN Relay;
    struct _WH_SYSTEM_CALL *Next;
} WH_SYSTEM_CALL;

typedef struct {
    KEVENT Start, Done;
} WH_SYSTEM_SHUTDOWN;

/* Reserved for the one shutdown notice. The worker can outlive its caller. */
static WH_SYSTEM_SHUTDOWN systemShutdownCall;
static BOOLEAN systemShutdownReady;
static NTSTATUS shutdownEarly(PVOID unused);

static KEVENT systemWork;
static KSPIN_LOCK systemPostLock, systemCallLock;
static LIST_ENTRY systemRequests;
static WH_SYSTEM_CALL *systemCallers;
static CREATE_SYSTEM_THREAD systemCreate;
static BOOLEAN systemReady;

static int systemProcess(void)
{
    return IoGetCurrentProcess() == PsInitialSystemProcess;
}

static ULONG systemTick(void)
{
    LARGE_INTEGER tick;
    KeQueryTickCount(&tick);
    return tick.LowPart;
}

static PLARGE_INTEGER systemTimeout(const WH_SYSTEM_BOUND *bound, PLARGE_INTEGER relative)
{
    if (!bound || !bound->Interval) return NULL;
    relative->QuadPart = WhSystemRemaining(bound->Start, systemTick(),
        KeQueryTimeIncrement(), bound->Interval);
    return relative;
}

PLARGE_INTEGER WhDeadlineWait(const WH_DEADLINE *deadline, PLARGE_INTEGER relative, BOOLEAN *expired)
{
    *expired = FALSE;
    if (!deadline) return NULL;
    relative->QuadPart = 0;
    if (deadline->TryPnp) return relative;
    relative->QuadPart = WhSystemRemaining(deadline->Start, systemTick(),
        KeQueryTimeIncrement(), deadline->Interval);
    *expired = (BOOLEAN)!relative->QuadPart;
    return relative;
}

static NTSTATUS systemWait(PVOID object, const WH_SYSTEM_BOUND *bound)
{
    LARGE_INTEGER relative;
    PLARGE_INTEGER timeout = systemTimeout(bound, &relative);
    if (timeout && !timeout->QuadPart) return STATUS_TIMEOUT;
    return KeWaitForSingleObject(object, Executive, KernelMode, FALSE, timeout);
}

static NTSTATUS systemStartThread(PKSTART_ROUTINE routine, PVOID argument)
{
    HANDLE handle;
    NTSTATUS status = systemCreate ? systemCreate(&handle, SYNCHRONIZE, NULL, NULL,
        NULL, routine, argument) : STATUS_PROCEDURE_NOT_FOUND;
    if (NT_SUCCESS(status)) ZwClose(handle);
    return status;
}

static void systemRelease(WH_SYSTEM_POST *request)
{
    if (WhInterlockedAdd(&request->Parties, -1) == 0) {
        if (request->Destroy) request->Destroy(request);
        WhFree(request);
    }
}

static WH_SYSTEM_POST *systemTakePost(void)
{
    WH_SYSTEM_POST *request = NULL;
    KIRQL old;
    KeAcquireSpinLock(&systemPostLock, &old);
    if (!IsListEmpty(&systemRequests)) {
        request = CONTAINING_RECORD(systemRequests.Flink, WH_SYSTEM_POST, Link);
        RemoveEntryList(&request->Link);
        InitializeListHead(&request->Link);
    }
    KeReleaseSpinLock(&systemPostLock, old);
    return request;
}

static VOID NTAPI systemFactory(PVOID unused)
{
    (void)unused;
    for (;;) {
        WH_SYSTEM_POST *request;
        systemWait(&systemWork, NULL);
        while ((request = systemTakePost()) != NULL) {
            request->Routine(request->Argument);
            KeSetEvent(&request->Done, IO_NO_INCREMENT, FALSE);
            systemRelease(request);
        }
    }
}

static VOID NTAPI systemShutdownWorker(PVOID context)
{
    WH_SYSTEM_SHUTDOWN *call = context;
    systemWait(&call->Start, NULL);
    shutdownEarly(NULL);
    KeSetEvent(&call->Done, IO_NO_INCREMENT, FALSE);
    PsTerminateSystemThread(STATUS_SUCCESS);
}

static void systemReserveShutdown(void)
{
    NTSTATUS status;
    KeInitializeEvent(&systemShutdownCall.Start, NotificationEvent, FALSE);
    KeInitializeEvent(&systemShutdownCall.Done, NotificationEvent, FALSE);
    status = systemStartThread(systemShutdownWorker, &systemShutdownCall);
    if (NT_SUCCESS(status)) systemShutdownReady = TRUE;
}

static void systemFactoryInit(void)
{
    NTSTATUS status;
    KeInitializeSpinLock(&systemCallLock);
    if (!systemProcess() || KeGetCurrentIrql() != PASSIVE_LEVEL) return;
    KeInitializeSpinLock(&systemPostLock);
    InitializeListHead(&systemRequests);
    KeInitializeEvent(&systemWork, SynchronizationEvent, FALSE);
    systemCreate = (CREATE_SYSTEM_THREAD)WhSystemRoutine("PsCreateSystemThread");
    status = systemStartThread(systemFactory, NULL);
    if (!NT_SUCCESS(status)) return;
    systemReady = TRUE;
    systemReserveShutdown();
}

static NTSTATUS systemPost(WH_SYSTEM_POST *request, const WH_SYSTEM_BOUND *bound, PBOOLEAN posted)
{
    static volatile LONG logged;
    LARGE_INTEGER relative;
    PLARGE_INTEGER timeout;
    NTSTATUS status;
    KIRQL old;
    *posted = FALSE;
    if (!systemReady) {
        if (!WK_XCHG(&logged, 1)) WhLog("host: System thread factory unavailable\n");
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    timeout = systemTimeout(bound, &relative);
    if (timeout && !timeout->QuadPart) return STATUS_TIMEOUT;
    KeInitializeEvent(&request->Done, NotificationEvent, FALSE);
    WhInterlockedAdd(&request->Parties, 1);
    KeAcquireSpinLock(&systemPostLock, &old);
    InsertTailList(&systemRequests, &request->Link);
    KeReleaseSpinLock(&systemPostLock, old);
    KeSetEvent(&systemWork, IO_NO_INCREMENT, FALSE);
    *posted = TRUE;
    status = systemWait(&request->Done, bound);
    if (status != STATUS_SUCCESS) {
        /* A dequeued request keeps the factory's reference through Done. */
        KeAcquireSpinLock(&systemPostLock, &old);
        if (!IsListEmpty(&request->Link)) {
            RemoveEntryList(&request->Link);
            *posted = FALSE;
        }
        KeReleaseSpinLock(&systemPostLock, old);
        if (!*posted) systemRelease(request);
    }
    return status;
}

static NTSTATUS systemCheckIrql(void)
{
    static volatile LONG logged;
    NTSTATUS status = WhSystemIrqlStatus(KeGetCurrentIrql());
    if (status != STATUS_SUCCESS && !WK_XCHG(&logged, 1))
        WhLog("host: System call refused above APC_LEVEL\n");
    return status;
}

NTSTATUS WhPostInSystem(WH_SYSTEM_STEP routine, PVOID argument)
{
    WH_SYSTEM_POST *post;
    BOOLEAN posted, marked;
    NTSTATUS status = systemCheckIrql();
    if (status != STATUS_SUCCESS) return status;
    if (systemProcess() && KeGetCurrentIrql() == PASSIVE_LEVEL) {
        marked = WhHostOutsideBegin();
        __try {
            routine(argument);
        } __finally {
            WhHostOutsideEnd(marked);
        }
        return STATUS_SUCCESS;
    }
    post = WhAlloc(NonPagedPool, sizeof(*post));
    if (!post) return STATUS_INSUFFICIENT_RESOURCES;
    post->Routine = routine;
    post->Argument = argument;
    post->Destroy = NULL;
    post->Parties = 1;
    marked = WhHostOutsideBegin();
    __try {
        status = systemPost(post, NULL, &posted);
    } __finally {
        WhHostOutsideEnd(marked);
        systemRelease(post);
    }
    return status;
}

static void systemCallDestroy(WH_SYSTEM_POST *request)
{
    WH_SYSTEM_CALL *call = (WH_SYSTEM_CALL *)request;
    if (call->Thread) ObDereferenceObject(call->Thread);
}

/* The list lock protects lookup only. Each worker owns its entry until
 * the reply arrives, including when the caller makes a nested System call. */
NTSTATUS WhCallOnSystemCaller(WH_SYSTEM_ACTION routine, PVOID context)
{
    WH_SYSTEM_CALL *call;
    PVOID thread = KeGetCurrentThread();
    KIRQL old;
    KeAcquireSpinLock(&systemCallLock, &old);
    for (call = systemCallers; call && call->Thread != thread; call = call->Next) ;
    KeReleaseSpinLock(&systemCallLock, old);
    if (!call) {
        NTSTATUS status;
        BOOLEAN marked = WhHostOutsideBegin();
        __try {
            status = routine(context);
        } __finally {
            WhHostOutsideEnd(marked);
        }
        return status;
    }
    call->Notification = routine;
    call->NotifyContext = context;
    KeSetEvent(&call->Notify, IO_NO_INCREMENT, FALSE);
    WhWaitForSingleObject(&call->Replied, Executive, KernelMode, FALSE, NULL);
    return call->Reply;
}

static VOID NTAPI systemCall(PVOID context)
{
    WH_SYSTEM_CALL *call = context;
    WH_SYSTEM_CALL **link;
    PVOID thread = KeGetCurrentThread();
    KIRQL old;
    call->Status = ObReferenceObjectByPointer(thread, 0, NULL, KernelMode);
    if (NT_SUCCESS(call->Status)) {
        call->Thread = thread;
        if (call->Relay) {
            KeAcquireSpinLock(&systemCallLock, &old);
            call->Next = systemCallers;
            systemCallers = call;
            KeReleaseSpinLock(&systemCallLock, old);
        }
        KeSetEvent(&call->Ready, IO_NO_INCREMENT, FALSE);
        call->Status = call->Action(call->Context);
        if (call->Relay) {
            KeAcquireSpinLock(&systemCallLock, &old);
            for (link = &systemCallers; *link != call; link = &(*link)->Next) ;
            *link = call->Next;
            KeReleaseSpinLock(&systemCallLock, old);
        }
    } else {
        WhLog("host: cannot reference System call thread (%08x)\n", call->Status);
        KeSetEvent(&call->Ready, IO_NO_INCREMENT, FALSE);
    }
    KeSetEvent(&call->Done, IO_NO_INCREMENT, FALSE);
    systemRelease(&call->Post);
    PsTerminateSystemThread(STATUS_SUCCESS);
}

static void systemCallCreate(PVOID context)
{
    WH_SYSTEM_CALL *call = context;
    call->CreateStatus = systemStartThread(systemCall, call);
    if (!NT_SUCCESS(call->CreateStatus)) systemRelease(&call->Post);
}

static NTSTATUS systemCallPost(PVOID context)
{
    WH_SYSTEM_CALL *call = context;
    BOOLEAN posted;
    NTSTATUS status;
    status = systemPost(&call->Post, &call->Bound, &posted);
    if (!posted) systemRelease(&call->Post);        /* worker reservation */
    return status;
}

static NTSTATUS systemCallWait(PVOID context)
{
    WH_SYSTEM_CALL *call = context;
    PVOID objects[2];
    NTSTATUS status;
    if (!NT_SUCCESS(call->CreateStatus)) {
        if (!call->Bound.Interval)
            WhLog("host: cannot create System call thread (%08x)\n", call->CreateStatus);
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    status = systemWait(&call->Ready, &call->Bound);
    if (status != STATUS_SUCCESS) return status;
    if (!call->Thread) {
        status = systemWait(&call->Done, &call->Bound);
    } else if (!call->Relay) {
        status = systemWait(call->Thread, &call->Bound);
    } else {
        objects[0] = call->Thread;
        objects[1] = &call->Notify;
        while ((status = KeWaitForMultipleObjects(2, objects, WaitAny, Executive,
                   KernelMode, FALSE, NULL, NULL)) == STATUS_WAIT_1) {
            call->Reply = call->Notification(call->NotifyContext);
            KeSetEvent(&call->Replied, IO_NO_INCREMENT, FALSE);
        }
    }
    return status == STATUS_SUCCESS ? call->Status : status;
}

/* Only shutdown can outlive its caller, and its context is NULL. A call
 * from the System process at PASSIVE_LEVEL runs inline unless ownThread
 * asks for a thread of its own, for its fresh kernel stack. */
static NTSTATUS runInSystemOn(WH_SYSTEM_ACTION action, PVOID context, ULONG seconds, BOOLEAN relay,
    BOOLEAN ownThread)
{
    static const WH_SYSTEM_OPS ops = { systemProcess, systemCallPost, systemCallCreate, systemCallWait };
    WH_SYSTEM_CALL *call;
    NTSTATUS status = systemCheckIrql();
    if (status != STATUS_SUCCESS) return status;
    if (seconds && !systemReady) return STATUS_INSUFFICIENT_RESOURCES;
    if (!seconds && !ownThread && systemProcess() && KeGetCurrentIrql() == PASSIVE_LEVEL)
        return action(context);
    call = WhAlloc(NonPagedPool, sizeof(*call));
    if (!call) return STATUS_INSUFFICIENT_RESOURCES;
    KeInitializeEvent(&call->Ready, NotificationEvent, FALSE);
    KeInitializeEvent(&call->Done, NotificationEvent, FALSE);
    KeInitializeEvent(&call->Notify, SynchronizationEvent, FALSE);
    KeInitializeEvent(&call->Replied, SynchronizationEvent, FALSE);
    call->Action = action;
    call->Context = context;
    call->Thread = NULL;
    call->Post.Parties = 2;        /* caller and prospective worker */
    call->Relay = relay;
    call->Bound.Start = seconds ? systemTick() : 0;
    call->Bound.Interval = WK_S64C(10000000) * seconds;
    call->Post.Routine = systemCallCreate;
    call->Post.Destroy = systemCallDestroy;
    call->Post.Argument = call;
    /* The factory also keeps bounded callers from waiting inside thread creation. */
    {
        BOOLEAN marked = WhHostOutsideBegin();
        __try {
            status = WhSystemSpawn(&ops, call, !seconds && KeGetCurrentIrql() == PASSIVE_LEVEL);
        } __finally {
            WhHostOutsideEnd(marked);
            systemRelease(&call->Post);
        }
    }
    return status;
}

static NTSTATUS runInSystem(WH_SYSTEM_ACTION action, PVOID context, ULONG seconds, BOOLEAN relay)
{
    return runInSystemOn(action, context, seconds, relay, FALSE);
}

/* The action on a new System thread, whatever the caller: a whole kernel
 * stack for work that a deeply nested caller has too little left for. */
NTSTATUS WhRunOnNewThread(WH_SYSTEM_ACTION action, PVOID context)
{
    return runInSystemOn(action, context, 0, FALSE, TRUE);
}

/* The same, waited for at most the given time; the context must outlive
 * the action (record 0183, section 4.2, "Shutdown"). */
NTSTATUS WhRunOnNewThreadBounded(WH_SYSTEM_ACTION action, PVOID context, ULONG seconds)
{
    return runInSystemOn(action, context, seconds, FALSE, TRUE);
}

NTSTATUS WhRunInSystem(WH_SYSTEM_ACTION action, PVOID context)
{
    return runInSystem(action, context, 0, FALSE);
}

NTSTATUS WhRunInSystemWithCaller(WH_SYSTEM_ACTION action, PVOID context)
{
    return runInSystem(action, context, 0, TRUE);
}

static WORK_QUEUE_ITEM shutdownWork;

static VOID NTAPI shutdownWorkItem(PVOID context)
{
    shutdownEarly(context);
}

static NTSTATUS runShutdownInSystem(BOOLEAN join)
{
    WH_SYSTEM_BOUND bound;
    NTSTATUS status = systemCheckIrql();
    if (status != STATUS_SUCCESS) return status;
    /* Without a System thread the joined path calls no handler either. */
    if (!join && !systemShutdownReady && !systemReady) return STATUS_INSUFFICIENT_RESOURCES;
    if (!join) WhLog("host: shutdown: starting shutdown work without waiting\n");
    if (!systemShutdownReady) {
        if (join) return runInSystem(shutdownEarly, NULL, 120, FALSE);
        ExInitializeWorkItem(&shutdownWork, shutdownWorkItem, NULL);
        ExQueueWorkItem(&shutdownWork, CriticalWorkQueue);
        return STATUS_SUCCESS;
    }
    bound.Start = systemTick();
    bound.Interval = WK_S64C(120) * 10000000;
    KeSetEvent(&systemShutdownCall.Start, IO_NO_INCREMENT, FALSE);
    return join ? systemWait(&systemShutdownCall.Done, &bound) : STATUS_SUCCESS;
}


static NTSTATUS unloadHostedService(PVOID context)
{
    return WhUnloadHostedService(context);
}

static NTSTATUS shutdownEarly(PVOID unused)
{
    (void)unused;
    WhShutdownEvents();
    WhIdleEnd();                       /* no idle request once the power pass begins */
    WhShutdownNonStorage();
    WhUsbBridgeStop(TRUE);
    WhConvertedKeysRemove();
    saveLog();
    return STATUS_SUCCESS;
}

typedef struct {
    NTSTATUS (*Action)(ULONG);
    ULONG Number;
    BOOLEAN Kernel, Entered;
} WH_NODE_REQUEST;

static NTSTATUS runNodeRequest(PVOID context)
{
    WH_NODE_REQUEST *request = context;
    NTSTATUS status = WhPnpRequestLock(request->Kernel);
    if (status != STATUS_SUCCESS) return status;
    request->Entered = TRUE;
    __try {
        status = request->Action(request->Number);
    } __finally {
        WhPnpUnlock();
    }
    return status;
}

static NTSTATUS nodeRequest(PIRP irp, PIO_STACK_LOCATION s, NTSTATUS (*action)(ULONG))
{
    WH_NODE_REQUEST request;
    NTSTATUS status;
    irp->IoStatus.Information = 0;
    request.Kernel = (BOOLEAN)(irp->RequestorMode == KernelMode);
    if (request.Kernel && WhPnpHeldByMe()) return STATUS_INVALID_DEVICE_STATE;
    if (request.Kernel && WhHostOutside()) {
        WhLog("host: node request while a host lock owner is outside, refused\n");
        return STATUS_INVALID_DEVICE_STATE;
    }
    if (s->Parameters.DeviceIoControl.InputBufferLength < 4 || s->Parameters.DeviceIoControl.OutputBufferLength < 4)
        return STATUS_BUFFER_TOO_SMALL;
    request.Action = action;
    request.Number = *(PULONG)irp->AssociatedIrp.SystemBuffer;
    request.Entered = FALSE;
    status = WhRunInSystem(runNodeRequest, &request);
    if (request.Kernel && !request.Entered && status == STATUS_INVALID_DEVICE_STATE)
        return status;
    *(PNTSTATUS)irp->AssociatedIrp.SystemBuffer = status;
    irp->IoStatus.Information = 4;
    return STATUS_SUCCESS;
}

static NTSTATUS hostNewRequest(PIRP irp);
static void kmdfRegistryCreate(PIRP irp, PIO_STACK_LOCATION s);
static NTSTATUS kmdfRegistryControl(PIRP irp, PIO_STACK_LOCATION s);
static NTSTATUS kmdfRegistryRelease(PFILE_OBJECT file, BOOLEAN cleanup);

static NTSTATUS controlDispatch(PDEVICE_OBJECT device, PIRP irp)
{
    PIO_STACK_LOCATION s = IoGetCurrentIrpStackLocation(irp);
    NTSTATUS status = STATUS_SUCCESS;
    (void)device;
    irp->IoStatus.Information = 0;
    if (s->MajorFunction == IRP_MJ_DEVICE_CONTROL && WhAudioControl(irp, s, &status)) {
        if (status == STATUS_PENDING) return status;
    } else if (s->MajorFunction == IRP_MJ_DEVICE_CONTROL) {
        ULONG out = s->Parameters.DeviceIoControl.OutputBufferLength;
        status = STATUS_SUCCESS;
        switch (s->Parameters.DeviceIoControl.IoControlCode) {
        case WH_IOCTL_LOG:
            irp->IoStatus.Information = WhLogCopy(irp->AssociatedIrp.SystemBuffer, out);
            break;
        case WH_IOCTL_EVENTS:
        case WH_IOCTL_EVENTS_LEVEL: {
            ULONG written;
            /* The I/O manager checks the handle's write access for the
             * level code; the device sets no FILE_OBJECT access fields. */
            status = WhEventControl(irp->AssociatedIrp.SystemBuffer,
                s->Parameters.DeviceIoControl.InputBufferLength, out,
                s->Parameters.DeviceIoControl.IoControlCode == WH_IOCTL_EVENTS_LEVEL, &written);
            irp->IoStatus.Information = written;
            break;
        }
        case WH_IOCTL_STATUS: {
            PULONG o = irp->AssociatedIrp.SystemBuffer;
            WH_DRIVER *d;
            ULONG n = 0;
            if (out < 8) { status = STATUS_BUFFER_TOO_SMALL; break; }
            for (d = WhDrivers; d; d = d->Next) n += d->Devices;
            o[0] = WhNtVersion;
            o[1] = n;
            irp->IoStatus.Information = 8;
            break;
        }
        case WH_IOCTL_SELFTEST:
            if (out < 4) { status = STATUS_BUFFER_TOO_SMALL; break; }
            *(PULONG)irp->AssociatedIrp.SystemBuffer = WhKernel2SelfTest() + WhWdmSelfTest() + WhWdm600SelfTest();
            irp->IoStatus.Information = 4;
            break;
        case WH_IOCTL_USB:
            irp->IoStatus.Information = WhUsbList(irp->AssociatedIrp.SystemBuffer, out);
            break;
        case WH_IOCTL_TREE:
            status = WhPnpRequestLock((BOOLEAN)(irp->RequestorMode == KernelMode));
            if (status == STATUS_SUCCESS) {
                __try {
                    irp->IoStatus.Information = WhTreeText(irp->AssociatedIrp.SystemBuffer, out);
                } __finally {
                    WhPnpUnlock();
                }
            }
            break;
        case WH_IOCTL_REMOVE: status = nodeRequest(irp, s, WhNodeRemove); break;
        case WH_IOCTL_RESTART: status = nodeRequest(irp, s, WhNodeRestart); break;
        case WH_IOCTL_RESCAN: status = nodeRequest(irp, s, WhNodeRescan); break;
        case WH_IOCTL_KMDF_REGISTRY: status = kmdfRegistryControl(irp, s); break;
        case WH_IOCTL_SAVEDLOG:
            irp->IoStatus.Information = savedLog(irp->AssociatedIrp.SystemBuffer, out);
            break;
        case WH_IOCTL_LEVELS:
            irp->IoStatus.Information = WhLevelText(irp->AssociatedIrp.SystemBuffer, out);
            break;
        case WK_IOCTL_HOST_CONTROLLERS:
        case WK_IOCTL_HOST_CONTROLLERS_V2:
            if (s->Parameters.DeviceIoControl.InputBufferLength)
                status = STATUS_INVALID_PARAMETER;
            else
                status = WhControllerInventory(irp->AssociatedIrp.SystemBuffer, out, &irp->IoStatus.Information,
                    (BOOLEAN)(s->Parameters.DeviceIoControl.IoControlCode == WK_IOCTL_HOST_CONTROLLERS_V2));
            break;
        case WK_IOCTL_HOST_NODE_KEY:
            status = WhNodeKeyQuery(irp->AssociatedIrp.SystemBuffer, s->Parameters.DeviceIoControl.InputBufferLength,
                out, &irp->IoStatus.Information);
            break;
        default:
            status = STATUS_INVALID_DEVICE_REQUEST;
        }
    } else if (s->MajorFunction == IRP_MJ_SHUTDOWN) {
        if (hostNewOwner == KeGetCurrentThread() || WhPnpHeldByMe())
            status = STATUS_INVALID_DEVICE_STATE;
        else if (WhClaimShutdownNotice(&shutdownClaimed)) {
            NTSTATUS early;
            BOOLEAN join = (BOOLEAN)!WhHostOutside();
            WhShutdownBegun = TRUE;    /* before the walk that tells the stacks */
            WkEvLogEvent(WK_EVLOG_HOST, WK_EVLOG_STOP, WK_EVLOG_INFO, 0, 0, 0, 0, 0);
            WhConvertedKeysClose();
            /* The registered threads' barrier (record 0040, section 4.5)
             * takes no host lock: run here before either path, so that it
             * holds when the rest is not joined or cannot be started. The
             * shutdown work's own call then finds it done. It waits, so
             * only where a wait is allowed, as the shutdown work's start. */
            if (KeGetCurrentIrql() <= APC_LEVEL) WhShutdownEvents();
            /* Record 0183, section 4.2: admission closed, one bounded release. */
            if (KeGetCurrentIrql() <= APC_LEVEL) WhTimerResShutdown();
            early = runShutdownInSystem(join);
            if (early == STATUS_TIMEOUT) WhLog("host: shutdown: not done in 120 s, going on\n");
            if (early == STATUS_INSUFFICIENT_RESOURCES)
                WhLog("host: shutdown: hosted shutdown handlers were not called because no System thread could be started\n");
        }
    } else if (s->MajorFunction == IRP_MJ_INTERNAL_DEVICE_CONTROL &&
               s->Parameters.DeviceIoControl.IoControlCode == WK_BOOT_IOCTL_HOST) {
        /* A boot provider's request (design record 0035, section 3), from a
         * kernel driver: internal controls do not come from programs. Its
         * Information is set there. */
        status = hostNewRequest(irp);
    } else if (s->MajorFunction == IRP_MJ_INTERNAL_DEVICE_CONTROL &&
               s->Parameters.DeviceIoControl.IoControlCode == WK_IOCTL_HOST_STORAGE_UNIT_V1) {
        if (irp->RequestorMode != KernelMode) status = STATUS_ACCESS_DENIED;
        else if (s->Parameters.DeviceIoControl.InputBufferLength != sizeof(PDEVICE_OBJECT) ||
                 s->Parameters.DeviceIoControl.OutputBufferLength != sizeof(WK_HOST_STORAGE_UPDATE_V1) ||
                 !irp->AssociatedIrp.SystemBuffer) status = STATUS_INVALID_PARAMETER;
        else if (!WhStorageSharedPort(*(PDEVICE_OBJECT *)irp->AssociatedIrp.SystemBuffer))
            status = STATUS_NO_SUCH_DEVICE;
        else {
            *(WK_HOST_STORAGE_UPDATE_V1 *)irp->AssociatedIrp.SystemBuffer = WhStorageUnitUpdate;
            irp->IoStatus.Information = sizeof(WK_HOST_STORAGE_UPDATE_V1);
        }
    } else if (s->MajorFunction == IRP_MJ_CLEANUP) {
        WhAudioCleanup(s->FileObject);
        status = kmdfRegistryRelease(s->FileObject, TRUE);
    } else if (s->MajorFunction == IRP_MJ_CREATE) {
        kmdfRegistryCreate(irp, s);
    } else if (s->MajorFunction != IRP_MJ_CLOSE)
        status = STATUS_INVALID_DEVICE_REQUEST;
    irp->IoStatus.Status = status;
    WhCompleteIrp(irp, IO_NO_INCREMENT);
    return status;
}

static NTSTATUS NTAPI hostDispatch(PDEVICE_OBJECT device, PIRP irp)
{
    if (WhMsiDevice(device)) return WhMsiDispatch(device, irp);
    if (device == control) return controlDispatch(device, irp);
    if (WhPdoFromDevice(device)) return WhPdoDispatch(device, irp);
    return WhInvalidRequest(device, irp);
}

static void imagePath(PWCHAR out, ULONG capacity, PCWSTR value)
{
    if (value[0] && value[1] == L':') {
        WhWcsCopy(out, L"\\DosDevices\\", capacity);
        WhWcsAppend(out, value, capacity);
    } else WhWcsCopy(out, value, capacity);
}

static void baseName(char *out, PCWSTR path)
{
    PCWSTR p, start = path;
    ULONG n = 0;
    for (p = path; *p; ++p) if (*p == L'\\' || *p == L'/' || *p == L':') start = p + 1;
    for (p = start; *p && n + 1 < WH_MAX_NAME; ++p) out[n++] = (char)(*p >= 'A' && *p <= 'Z' ? *p + 32 : *p);
    out[n] = 0;
}

static void report(HANDLE key, NTSTATUS status, ULONG devices)
{
    WhSetValue(key, L"HostStatus", REG_DWORD, &status, 4);
    WhSetValue(key, L"HostDevices", REG_DWORD, &devices, 4);
}

/* After every driver's entry point and the PCI walk: each driver's result.
 * A driver with hardware IDs that is in no started stack reports
 * STATUS_NO_SUCH_DEVICE, as before. */
static void reportAll(HANDLE drivers)
{
    WH_DRIVER *d;
    for (d = WhDrivers; d; d = d->Next) {
        HANDLE key;
        NTSTATUS status = d->Status;
        if (NT_SUCCESS(status) && d->HardwareIds && !d->Devices) status = STATUS_NO_SUCH_DEVICE;
        WhLog("host: %S in %u stack(s) (%x)\n", d->Service, d->Devices, status);
        if (NT_SUCCESS(WhOpenKey(&key, drivers, d->Service, FALSE))) { report(key, status, d->Devices); ZwClose(key); }
    }
}

static NTSTATUS loadGeneration(WH_DRIVER *driver, HANDLE key, PCWSTR value, BOOLEAN first)
{
    WCHAR path[300];
    char name[WH_MAX_NAME];
    UNICODE_STRING image;
    PIMAGE_NT_HEADERS nt;
    WH_ENTRY entry;
    ULONG bytes = 4, type, outerQuirks = WhPortQuirks;
    KIRQL old;
    NTSTATUS status;
    BOOLEAN entered, returned = FALSE;
    BOOLEAN fresh = (BOOLEAN)(!first || driver->KmdfLibrary);
    WH_MODULE *retired = NULL;
    imagePath(path, 300, value);
    RtlInitUnicodeString(&image, path);
    baseName(name, value);
    WhLog("host: loading %S from %wZ\n", driver->Service, &image);
    WhPortQuirks = 0;
    __try {
        if (!driver->KmdfLibrary &&
            NT_SUCCESS(WhQueryValue(key, L"PortQuirks", &type, &WhPortQuirks, &bytes)) && WhPortQuirks)
            WhLog("host: %S port quirks %x\n", driver->Service, WhPortQuirks);
        WhLevelForImage(driver->KmdfLibrary ? NULL : key, driver->Service);
        status = WhShutdownBegun ? STATUS_DEVICE_NOT_READY :
            fresh ? WhLoadFreshImage(&image, name, &driver->Image,
            driver->KmdfLibrary) :
            WhLoadImage(&image, name, &driver->Image);
    } __finally {
        WhPortQuirks = driver->KmdfLibrary ? outerQuirks : 0;
    }
    if (!NT_SUCCESS(status)) {
        WhLog("host: %S image failed %x\n", driver->Service, status);
        return status;
    }
    nt = WhImageHeaders(driver->Image->Base);
    if (driver->KmdfLibrary && (!nt || !nt->OptionalHeader.AddressOfEntryPoint ||
        nt->OptionalHeader.AddressOfEntryPoint >= driver->Image->Size))
        status = STATUS_INVALID_IMAGE_FORMAT;
    else status = WhCreateDriver(driver);
    if (!NT_SUCCESS(status)) {
        if (fresh) WhRetireModule(driver->Image);
        driver->Image = NULL;
        return status;
    }
    KeAcquireSpinLock(&WhGlobalLock, &old);
    WhZero(&driver->Rundown, sizeof(driver->Rundown));
    driver->ReloadRequested = FALSE;
    driver->InboundAttachment = FALSE;
    driver->Rundown.WorkUnknown = driver->Image->WorkUnknown;
    if (first) {
        driver->Next = WhDrivers;
        WhDrivers = driver;
    }
    KeReleaseSpinLock(&WhGlobalLock, old);
    /* Entry can call back into the host. Publish the object before entry,
     * but keep AddDevice closed until entry has returned successfully. */
    entry = (WH_ENTRY)(driver->Image->Base + nt->OptionalHeader.AddressOfEntryPoint);
    driver->Object->DriverInit = (PDRIVER_INITIALIZE)entry;
    status = STATUS_UNSUCCESSFUL;
    __try {
        status = WhXpRunDriverEntry(entry, driver->Object, &driver->RegistryPath);
        WhLog("host: %S DriverEntry -> %x\n", driver->Service, status);
        returned = TRUE;
    } __finally {
        if (!returned) status = STATUS_UNSUCCESSFUL;
        entered = (BOOLEAN)NT_SUCCESS(status);
        KeAcquireSpinLock(&WhGlobalLock, &old);
        driver->Status = status;
        if (fresh) {
            if (entered) {
                driver->Image->Loading = FALSE;
                WhUnloadReloadEnd(&driver->Unload, TRUE);
            } else {
                WH_UNLOAD_BLOCKERS b = { 0 };
                WhUnloadSnapshot(&driver->Rundown, &b);
                b.DeviceObjects = b.DeviceObjects || driver->Object->DeviceObject != NULL;
                b.Registrations = driver->Registrations != 0;
                b.Retained = driver->Extensions != NULL || driver->InboundAttachment ||
                    driver->Image->Pinned;
                if (WhUnloadReloadFailed(&driver->Unload, &b)) {
                    retired = driver->Image;
                    driver->Image = NULL;
                }
            }
        }
        if (entered) driver->CanAdd = driver->Object->DriverExtension->AddDevice != NULL;
        driver->Ready = entered;
        KeReleaseSpinLock(&WhGlobalLock, old);
        if (!entered) WhXpDropReinit(driver->Object);
        if (retired) {
            WhDestroyDriver(driver);
            WhRetireModule(retired);
        }
    }
    return status;
}

static volatile BOOLEAN holding;
static PKTHREAD holdOwner;              /* the thread that ends the hold */
static BOOLEAN holdBridge;              /* it starts the WINUSB bridge too */

/* The drivers held back, not loaded and in no other list. Added under
 * admission, each whole before it is linked, once each. A PCI publication
 * reads them without a lock, so they stay until the system stops: some
 * kilobytes at most. */
static WH_DRIVER *heldDrivers;
/* Until the devices are matched again after the late load: one that a held
 * driver serves gets no filter alone, and a composite one is not split. */
static volatile BOOLEAN reserving;

static WH_DRIVER *heldDriver(PCWSTR service)
{
    WH_DRIVER *d;
    for (d = heldDrivers; d; d = d->Next)
        if (WhIdEqual((const WH_WCHAR *)d->Service, (const WH_WCHAR *)service)) return d;
    return NULL;
}

/* The drivers held back, until the devices are matched again after the late
 * load; only their names, IDs and recorded settings are of use. */
WH_DRIVER *WhHeldDrivers(void) { return reserving ? heldDrivers : NULL; }

/* Whether a driver held back is the function driver for one of these IDs. */
BOOLEAN WhHeldFor(PCWSTR ids)
{
    WH_DRIVER *d;
    PCWSTR id, p;
    if (!reserving) return FALSE;
    for (d = heldDrivers; d; d = d->Next)
        for (id = ids; d->HardwareIds && *id; id += WhWcsLen(id) + 1)
            for (p = d->HardwareIds; *p; p += WhWcsLen(p) + 1)
                if (WhIdEqual((const WH_WCHAR *)p, (const WH_WCHAR *)id) && WhDriverIsFunction(d, id)) return TRUE;
    return FALSE;
}

/* The drivers that a device's settings name as filters, whatever the device:
 * found before the first driver is loaded, under hostNewLock. */
static PWCHAR holdFilters;

/* The keys readFilters (hbus.c) and WhApplyAddReg (hpnp.c) take a device's
 * filters from, by their names in Devices\<key> or AddReg\<ID>. */
static BOOLEAN filterKey(PCWSTR name)
{
    static const PCWSTR names[] = { L"Device Parameters", L"Hardware", L"Driver" };
    ULONG i;
    for (i = 0; i < sizeof(names) / sizeof(names[0]); ++i)
        if (WhIdEqual((const WH_WCHAR *)name, (const WH_WCHAR *)names[i])) return TRUE;
    return FALSE;
}

/* The names in Devices\<key> and its keys (DEPTH 2 for Devices), or in the
 * parts of Drivers\<name>\AddReg\<ID> and their keys (INF, DEPTH 5 for
 * Drivers), each value read as readFilters reads it. */
static void filterNames(HANDLE key, ULONG depth, BOOLEAN inf)
{
    static const PCWSTR value[2] = { L"UpperFilters", L"LowerFilters" };
    enum { ROOM = 512, FILTERS = 252 };                 /* readFilters takes no longer list */
    PUCHAR buffer = WhAlloc(PagedPool, ROOM + 4);       /* not the stack: NT 3.1 */
    KEY_BASIC_INFORMATION *info = (KEY_BASIC_INFORMATION *)buffer;
    HANDLE child;
    PCWSTR p;
    ULONG i;
    if (!buffer) {
        WhLog("host: no memory for the filters' names below a key: those there wait as other drivers do\n");
        return;
    }
    for (i = 0; i < 2 && depth <= 1; ++i) {
        ULONG type = 0, bytes = FILTERS;
        WhZero(buffer, ROOM + 4);
        if (!NT_SUCCESS(WhQueryValue(key, value[i], &type, buffer, &bytes)) || (type != REG_MULTI_SZ && type != REG_SZ)) continue;
        for (p = (PCWSTR)buffer; *p; p += WhWcsLen(p) + 1)
            if (!WhHoldAdd((WH_WCHAR *)holdFilters, WH_HOLD_NAMES, (const WH_WCHAR *)p))
                WhLog("host: no room for the filter %S: it waits as other drivers do\n", p);
    }
    for (i = 0; depth; ++i) {
        ULONG got;
        NTSTATUS status;
        WhZero(buffer, ROOM + 4);
        status = ZwEnumerateKey(key, i, KeyBasicInformation, info, ROOM, &got);
        if (status == STATUS_BUFFER_OVERFLOW) continue;         /* no name of the host's is that long */
        if (!NT_SUCCESS(status)) break;
        if ((depth == 1 || (inf && depth == 2)) && !filterKey(info->Name)) continue;
        if (inf && depth == 4 && !WhIdEqual((const WH_WCHAR *)info->Name, (const WH_WCHAR *)L"AddReg")) continue;
        if (!NT_SUCCESS(WhOpenKey(&child, key, info->Name, FALSE))) continue;
        filterNames(child, depth - 1, inf);
        ZwClose(child);
    }
    WhFree(buffer);
}

/* While the host holds drivers back (hhold.h): whether this one, not yet
 * published, is loaded at once. Several INFs can name one driver, each with
 * its class, so every ID is asked. */
static BOOLEAN holdEarly(WH_DRIVER *driver)
{
    WCHAR text[2][WH_CLASS_CHARS];
    static const PCWSTR value[2] = { L"Class", L"ClassGuid" };
    PCWSTR id;
    ULONG i;
    if (holdFilters && holdFilters[WhHoldFind((const WH_WCHAR *)holdFilters, (const WH_WCHAR *)driver->Service)]) return TRUE;
    for (id = driver->HardwareIds; id && *id; id += WhWcsLen(id) + 1) {
        HANDLE key;
        text[0][0] = text[1][0] = 0;
        if (NT_SUCCESS(WhOpenAddReg(driver, id, NULL, &key))) {
            for (i = 0; i < 2; ++i) {
                ULONG type = 0, bytes = (WH_CLASS_CHARS - 1) * sizeof(WCHAR);
                if (!NT_SUCCESS(WhQueryValue(key, value[i], &type, text[i], &bytes)) || type != REG_SZ) bytes = 0;
                text[i][bytes / sizeof(WCHAR)] = 0;
            }
            ZwClose(key);
        }
        if (WhHoldEarly((const WH_WCHAR *)id, (const WH_WCHAR *)text[0], (const WH_WCHAR *)text[1])) return TRUE;
    }
    return FALSE;
}

static NTSTATUS hostDriver(HANDLE drivers, PCWSTR service)
{
    WCHAR value[260];
    ULONG bytes = sizeof(value) - 2, type, start = 3, startBytes = 4;
    HANDLE key;
    WH_DRIVER *driver;
    NTSTATUS status;
    if (holding && heldDriver(service)) return STATUS_SUCCESS;
    status = WhOpenKey(&key, drivers, service, FALSE);
    if (!NT_SUCCESS(status)) return status;
    if (NT_SUCCESS(WhQueryValue(key, L"Start", &type, &start, &startBytes)) && start == 4) { ZwClose(key); return STATUS_SUCCESS; }
    status = WhQueryValue(key, L"ImagePath", &type, value, &bytes);
    if (!NT_SUCCESS(status)) { WhLog("host: %S has no ImagePath\n", service); report(key, status, 0); ZwClose(key); return status; }
    value[bytes / 2] = 0;
    driver = WhAlloc(NonPagedPool, sizeof(*driver));
    if (!driver) { ZwClose(key); return STATUS_INSUFFICIENT_RESOURCES; }
    WhWcsCopy(driver->Service, service, WH_MAX_NAME);
    {
        ULONG total = (ULONG)(WhWcsLen(WhHostRegistryPath.Buffer) + WhWcsLen(service) + 16) * 2;
        PWCHAR rp = WhAlloc(NonPagedPool, total), dn = WhAlloc(NonPagedPool, (WhWcsLen(service) + 16) * 2);
        if (!rp || !dn) {
            /* Nothing of it is published: what was taken goes (design record
             * 0035, section 3, a load tried again). */
            WhFree(rp);
            WhFree(dn);
            WhFree(driver);
            ZwClose(key);
            return STATUS_INSUFFICIENT_RESOURCES;
        }
        WhWcsCopy(rp, WhHostRegistryPath.Buffer, total / 2);
        WhWcsAppend(rp, L"\\Drivers\\", total / 2);
        WhWcsAppend(rp, service, total / 2);
        RtlInitUnicodeString(&driver->RegistryPath, rp);
        WhWcsCopy(dn, L"\\Driver\\", WhWcsLen(service) + 16);
        WhWcsAppend(dn, service, WhWcsLen(service) + 16);
        RtlInitUnicodeString(&driver->DriverName, dn);
    }
    /* An INF of many models (rdcuxhci.inf lists 157 IDs) needs more than a
     * first guess: the value's size is asked when it does not fit. */
    bytes = 2048;
    driver->HardwareIds = WhAlloc(NonPagedPool, bytes + 4);
    if (driver->HardwareIds && WhQueryValue(key, L"HardwareIds", &type, driver->HardwareIds, &bytes) == STATUS_BUFFER_OVERFLOW) {
        WhFree(driver->HardwareIds);
        driver->HardwareIds = bytes < 0x10000 ? WhAlloc(NonPagedPool, bytes + 4) : NULL;
    }
    if (driver->HardwareIds && NT_SUCCESS(WhQueryValue(key, L"HardwareIds", &type, driver->HardwareIds, &bytes))) {
        PWCHAR p;
        driver->HardwareIds[bytes / 2] = 0;
        driver->HardwareIds[bytes / 2 + 1] = 0;
        for (p = driver->HardwareIds; *p || p[1]; ++p) if (*p >= 'a' && *p <= 'z') *p -= 32;
    } else { WhFree(driver->HardwareIds); driver->HardwareIds = NULL; }
    if (WhShutdownBegun || (holding && !holdEarly(driver))) {
        ZwClose(key);
        if (!WhShutdownBegun) {
            WhLog("host: %S " WK_EARLY_WAITS "\n", service);
            driver->Next = heldDrivers;
            heldDrivers = driver;
            return STATUS_SUCCESS;
        }
        WhFree(driver->HardwareIds);
        WhFree(driver->RegistryPath.Buffer);
        WhFree(driver->DriverName.Buffer);
        WhFree(driver);
        return STATUS_SUCCESS;
    }
    __try {
        __try {
            status = loadGeneration(driver, key, value, TRUE);
        } __finally {
            if (!driver->Object) {
                WhFree(driver->HardwareIds);
                WhFree(driver->RegistryPath.Buffer);
                WhFree(driver->DriverName.Buffer);
                WhFree(driver);
            }
        }
        if (!WhShutdownBegun) report(key, status, 0);
    } __finally {
        ZwClose(key);
    }
    return status;
}

/* ------------------------------------------- the system's start (record 0035) */

static PFILE_OBJECT kmdfRegistryFile;   /* under WhGlobalLock */
static ULONG kmdfNativeCalls;           /* under WhGlobalLock */
static void wakeReloads(void);

/* Self-relative SECURITY_DESCRIPTOR and ACCESS_ALLOWED_ACEs as laid out in
 * the Windows 2000 SDK winnt.h. S-1-5-18 and S-1-5-32-544 are SYSTEM and
 * Builtin Administrators. The other control operations keep their access. */
typedef struct {
    UCHAR Revision, Reserved;
    USHORT Control;
    ULONG Owner, Group, Sacl, Dacl;
    ACL Acl;
    struct { UCHAR Type, Flags; USHORT Size; ACCESS_MASK Mask; UCHAR Sid[12]; } System;
    struct { UCHAR Type, Flags; USHORT Size; ACCESS_MASK Mask; UCHAR Sid[16]; } Admins;
    UCHAR OwnerSid[12], GroupSid[16];
} WH_KMDF_REGISTRY_SD;

#define WH_SYSTEM_SID { 1, 1, 0, 0, 0, 0, 0, 5, 18, 0, 0, 0 }
#define WH_ADMINS_SID { 1, 2, 0, 0, 0, 0, 0, 5, 32, 0, 0, 0, 32, 2, 0, 0 }
static const WH_KMDF_REGISTRY_SD kmdfRegistrySd = {
    SECURITY_DESCRIPTOR_REVISION, 0, 0x8004, /* SE_SELF_RELATIVE | SE_DACL_PRESENT */
    FIELD_OFFSET(WH_KMDF_REGISTRY_SD, OwnerSid), FIELD_OFFSET(WH_KMDF_REGISTRY_SD, GroupSid),
    0, FIELD_OFFSET(WH_KMDF_REGISTRY_SD, Acl),
    { ACL_REVISION, 0, 52, 2, 0 },
    { 0, 0, 20, FILE_WRITE_DATA, WH_SYSTEM_SID },
    { 0, 0, 24, FILE_WRITE_DATA, WH_ADMINS_SID },
    WH_SYSTEM_SID, WH_ADMINS_SID
};
#undef WH_SYSTEM_SID
#undef WH_ADMINS_SID

static void kmdfRegistryCreate(PIRP irp, PIO_STACK_LOCATION s)
{
    PIO_SECURITY_CONTEXT security = s->Parameters.Create.SecurityContext;
    GENERIC_MAPPING mapping = {FILE_GENERIC_READ, FILE_GENERIC_WRITE, FILE_GENERIC_EXECUTE, FILE_ALL_ACCESS};
    ACCESS_MASK granted;
    NTSTATUS status;

    /* FILE_WRITE_ACCESS alone can grant any user the ability to stall the
     * loader. Check the create subject without changing the device's ACL. */
    if (irp->RequestorMode == UserMode && KeGetCurrentIrql() == PASSIVE_LEVEL &&
        s->FileObject && security && security->AccessState &&
        SeAccessCheck((PSECURITY_DESCRIPTOR)&kmdfRegistrySd, &security->AccessState->SubjectSecurityContext, FALSE,
                      FILE_WRITE_DATA, 0, NULL, &mapping, UserMode, &granted, &status))
        s->FileObject->FsContext = &kmdfRegistryFile;
}

static void kmdfRegistryWakeLoader(void)
{
    KeSetEvent(&hostNewLock, IO_NO_INCREMENT, FALSE);
    wakeReloads();
}

static NTSTATUS kmdfRegistryRelease(PFILE_OBJECT file, BOOLEAN cleanup)
{
    KIRQL old;
    BOOLEAN release;

    if (!file) return cleanup ? STATUS_SUCCESS : STATUS_INVALID_PARAMETER;
    KeAcquireSpinLock(&WhGlobalLock, &old);
    /* Cleanup can run while another handle reference has an IOCTL in flight.
     * FsContext belongs to this device and marks the cleaned-up file object. */
    if (cleanup) file->FsContext = file;
    release = (BOOLEAN)(kmdfRegistryFile == file);
    if (release) kmdfRegistryFile = NULL;
    KeReleaseSpinLock(&WhGlobalLock, old);
    if (release) kmdfRegistryWakeLoader();
    return release || cleanup ? STATUS_SUCCESS : STATUS_INVALID_DEVICE_STATE;
}

static NTSTATUS kmdfRegistryControl(PIRP irp, PIO_STACK_LOCATION s)
{
    PFILE_OBJECT file = s->FileObject;
    LARGE_INTEGER wait;
    ULONG operation;
    KIRQL old;
    PVOID context;
    NTSTATUS status;

    if (irp->RequestorMode != UserMode || KeGetCurrentIrql() != PASSIVE_LEVEL)
        return STATUS_ACCESS_DENIED;
    if (!file || s->Parameters.DeviceIoControl.InputBufferLength != sizeof(operation) ||
        s->Parameters.DeviceIoControl.OutputBufferLength || !irp->AssociatedIrp.SystemBuffer)
        return STATUS_INVALID_PARAMETER;
    operation = *(PULONG)irp->AssociatedIrp.SystemBuffer;
    if (operation == WH_KMDF_REGISTRY_RELEASE) return kmdfRegistryRelease(file, FALSE);
    if (operation != WH_KMDF_REGISTRY_ACQUIRE) return STATUS_INVALID_PARAMETER;
    KeAcquireSpinLock(&WhGlobalLock, &old);
    context = file->FsContext;
    KeReleaseSpinLock(&WhGlobalLock, old);
    if (context != &kmdfRegistryFile) return STATUS_ACCESS_DENIED;
    if (hostNewOwner == KeGetCurrentThread() || WhPnpHeldByMe()) return STATUS_DEVICE_BUSY;

    /* The Windows 2000 DDK KeWaitForSingleObject contract uses negative
     * 100-nanosecond intervals for relative timeouts. */
    wait.QuadPart = -WK_S64C(50000000);
    if (KeWaitForSingleObject(&hostNewLock, Executive, KernelMode, FALSE, &wait) != STATUS_SUCCESS)
        return STATUS_DEVICE_BUSY;
    status = STATUS_DEVICE_BUSY;
    __try {
        KeAcquireSpinLock(&WhGlobalLock, &old);
        if (file->FsContext != &kmdfRegistryFile) status = STATUS_FILE_CLOSED;
        else if (!kmdfNativeCalls) {
            kmdfRegistryFile = file;
            status = STATUS_SUCCESS;
        }
        KeReleaseSpinLock(&WhGlobalLock, old);
    } __finally {
        if (status != STATUS_SUCCESS) kmdfRegistryWakeLoader();
    }
    return status;
}

typedef NTSTATUS (NTAPI *WH_DRIVER_SERVICE)(PUNICODE_STRING);

static unsigned short foldKmdfServiceChar(unsigned short c)
{
    return RtlUpcaseUnicodeChar(c);
}

static BOOLEAN kmdfNotFound(NTSTATUS status)
{
    return status == STATUS_OBJECT_NAME_NOT_FOUND || status == STATUS_OBJECT_PATH_NOT_FOUND;
}

static BOOLEAN kmdfNativeOpenFailure(NTSTATUS status)
{
    return kmdfNotFound(status) || status == STATUS_OBJECT_NAME_INVALID ||
        status == STATUS_OBJECT_PATH_SYNTAX_BAD || status == STATUS_OBJECT_PATH_INVALID ||
        status == STATUS_OBJECT_TYPE_MISMATCH || status == STATUS_INVALID_PARAMETER;
}

typedef NTSTATUS (NTAPI *WH_QUERY_OBJECT_NAME)(PVOID, PVOID, ULONG, PULONG);

typedef struct {
    UNICODE_STRING CallerPath;
    PUNICODE_STRING KeyName;
    KEY_BASIC_INFORMATION *BasicName;
    PWCHAR Service;
    ULONG ServiceChars;
    BOOLEAN Matched;
    BOOLEAN RefusalLogged;
    BOOLEAN Quiet;          /* a probe below 6.00: its refusals are not logged */
    BOOLEAN LibraryNamed;   /* the key is named WkWdf01000 or Wdf01000 */
} WH_KMDF_MATCH;

static BOOLEAN kmdfNameBufferStatus(NTSTATUS status)
{
    return status == STATUS_BUFFER_TOO_SMALL || status == STATUS_BUFFER_OVERFLOW ||
        status == STATUS_INFO_LENGTH_MISMATCH;
}

static NTSTATUS kmdfQueryObjectName(HANDLE key, WH_QUERY_OBJECT_NAME query, PUNICODE_STRING *name)
{
    PVOID object;
    PUNICODE_STRING info = NULL;
    ULONG bytes = 0;
    NTSTATUS status = ObReferenceObjectByHandle(key, 0, NULL, KernelMode, &object, NULL);
    if (status != STATUS_SUCCESS) return status;
    status = query(object, NULL, 0, &bytes);
    if (kmdfNameBufferStatus(status) && bytes >= sizeof(*info)) {
        info = WhAlloc(PagedPool, bytes);
        status = info ? query(object, info, bytes, &bytes) : STATUS_INSUFFICIENT_RESOURCES;
    }
    ObDereferenceObject(object);
    if (status == STATUS_SUCCESS && (!info || !info->Buffer || !info->Length ||
        info->Length % sizeof(WCHAR))) status = STATUS_INFO_LENGTH_MISMATCH;
    if (status == STATUS_SUCCESS) *name = info;
    else WhFree(info);
    return status;
}

static NTSTATUS kmdfQueryBasicName(HANDLE key, KEY_BASIC_INFORMATION **name)
{
    KEY_BASIC_INFORMATION *info = NULL;
    ULONG bytes = 0;
    NTSTATUS status = ZwQueryKey(key, KeyBasicInformation, NULL, 0, &bytes);
    if (kmdfNameBufferStatus(status) && bytes >= FIELD_OFFSET(KEY_BASIC_INFORMATION, Name)) {
        info = WhAlloc(PagedPool, bytes);
        status = info ? ZwQueryKey(key, KeyBasicInformation, info, bytes, &bytes) :
            STATUS_INSUFFICIENT_RESOURCES;
    }
    if (status == STATUS_SUCCESS && (!info || info->NameLength % sizeof(WCHAR) ||
        bytes < FIELD_OFFSET(KEY_BASIC_INFORMATION, Name) ||
        info->NameLength > bytes - FIELD_OFFSET(KEY_BASIC_INFORMATION, Name)))
        status = STATUS_INFO_LENGTH_MISMATCH;
    if (status == STATUS_SUCCESS) *name = info;
    else WhFree(info);
    return status;
}

static NTSTATUS kmdfVersionService(HANDLE version, PWCHAR *service, PULONG chars)
{
    ULONG type, bytes = 0;
    PWCHAR value = NULL;
    NTSTATUS status = WhQueryValue(version, L"Service", &type, NULL, &bytes);
    if ((status == STATUS_BUFFER_OVERFLOW || status == STATUS_BUFFER_TOO_SMALL) && bytes) {
        if (bytes > (ULONG)-1 - sizeof(KEY_VALUE_PARTIAL_INFORMATION))
            return STATUS_NAME_TOO_LONG;
        value = WhAlloc(PagedPool, bytes + sizeof(WCHAR));
        status = value ? WhQueryValue(version, L"Service", &type, value, &bytes) :
            STATUS_INSUFFICIENT_RESOURCES;
    }
    if (status == STATUS_SUCCESS && value && type == REG_SZ && !(bytes % sizeof(WCHAR))) {
        ULONG length = 0;
        while (length < bytes / sizeof(WCHAR) && value[length]) ++length;
        if (length) {
            value[length] = 0;
            *service = value;
            *chars = length;
            return STATUS_SUCCESS;
        }
    }
    WhFree(value);
    return kmdfNotFound(status) ? STATUS_SUCCESS : status;
}

static NTSTATUS kmdfMatchService(WH_KMDF_MATCH *request, WH_QUERY_OBJECT_NAME query,
    HANDLE version)
{
    static const WCHAR prefix[] = L"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\";
    PWCHAR service = NULL;
    ULONG chars, prefixBytes = sizeof(prefix) - sizeof(WCHAR);
    UNICODE_STRING path;
    HANDLE library;
    PUNICODE_STRING name = NULL;
    NTSTATUS status;
    if (WhKmdfBootRoute == WK_WDF_OWN) {
        static const WCHAR ownService[] = L"WkWdf01000";
        WCHAR text[sizeof(ownService) / sizeof(WCHAR)];
        ULONG bytes;
        status = version ? WkWdfReadValue(version, L"Service", REG_SZ, text, sizeof(text), &bytes) :
            STATUS_OBJECT_NAME_NOT_FOUND;
        if (!kmdfNotFound(status)) {
            if (!NT_SUCCESS(status)) return status;
            if (bytes % sizeof(WCHAR) ||
                !WkWdfRouteEqual(text, bytes / sizeof(WCHAR), sizeof(WCHAR), "wkwdf01000"))
                return STATUS_INVALID_PARAMETER;
        }
        service = WhAlloc(PagedPool, sizeof(ownService));
        if (!service) return STATUS_INSUFFICIENT_RESOURCES;
        WhCopy(service, ownService, sizeof(ownService));
        chars = sizeof(ownService) / sizeof(WCHAR) - 1;
    } else {
        status = kmdfVersionService(version, &service, &chars);
        if (status != STATUS_SUCCESS || !service) return status;
    }
    if (chars > (0xfffe - prefixBytes) / sizeof(WCHAR)) status = STATUS_NAME_TOO_LONG;
    else {
        path.Length = path.MaximumLength = (USHORT)(prefixBytes + chars * sizeof(WCHAR));
        path.Buffer = WhAlloc(PagedPool, path.Length);
        if (!path.Buffer) status = STATUS_INSUFFICIENT_RESOURCES;
        else {
            WhCopy(path.Buffer, prefix, prefixBytes);
            WhCopy(path.Buffer + prefixBytes / sizeof(WCHAR), service, chars * sizeof(WCHAR));
            status = WhOpenServiceKey(&library, &path);
            WhFree(path.Buffer);
            if (kmdfNotFound(status)) status = STATUS_SUCCESS;
            else if (kmdfNativeOpenFailure(status)) {
                WhFree(service);
                return STATUS_SUCCESS;
            } else if (status == STATUS_SUCCESS) {
                status = kmdfQueryObjectName(library, query, &name);
                ZwClose(library);
            }
        }
    }
    if (status == STATUS_SUCCESS) {
        PUNICODE_STRING caller = request->KeyName;
        /* Handles to the same registry cell share its key control block name. */
        request->Matched = (BOOLEAN)(name && caller->Length == name->Length &&
            RtlCompareMemory(caller->Buffer, name->Buffer, name->Length) == name->Length);
        if (request->Matched || (!request->Service && Wh600ServiceMatches(request->BasicName->Name,
            request->BasicName->NameLength / sizeof(WCHAR), service, chars, foldKmdfServiceChar))) {
            WhFree(request->Service);
            request->Service = service;
            request->ServiceChars = chars;
            service = NULL;
        }
    }
    WhFree(name);
    WhFree(service);
    return status;
}

static NTSTATUS kmdfMatchVersions(WH_KMDF_MATCH *request, WH_QUERY_OBJECT_NAME query)
{
    static const WCHAR versionsPath[] =
        L"\\Registry\\Machine\\System\\CurrentControlSet\\Control\\Wdf\\Kmdf\\KmdfLibrary\\Versions";
    HANDLE versions;
    ULONG index;
    NTSTATUS status;
    if (WhKmdfBootRoute == WK_WDF_OWN) {
        status = WhOpenKey(&versions, NULL, WK_WDFLDR_ROOT L"\\Kmdf\\KmdfLibrary\\Versions\\1", FALSE);
        if (kmdfNotFound(status)) return kmdfMatchService(request, query, NULL);
        if (!NT_SUCCESS(status)) return status;
        status = kmdfMatchService(request, query, versions);
        ZwClose(versions);
        return status;
    }
    if (WhKmdfBootRoute != WK_WDF_MICROSOFT) return STATUS_SUCCESS;
    status = WhOpenKey(&versions, NULL, versionsPath, FALSE);
    if (status != STATUS_SUCCESS) return kmdfNotFound(status) ? STATUS_SUCCESS : status;
    for (index = 0; !request->Matched; ++index) {
        UCHAR buffer[sizeof(KEY_BASIC_INFORMATION) + 2 * WH_MAX_NAME];
        KEY_BASIC_INFORMATION *info = (KEY_BASIC_INFORMATION *)buffer;
        WCHAR major[WH_MAX_NAME];
        ULONG got, chars, i;
        HANDLE version;
        status = ZwEnumerateKey(versions, index, KeyBasicInformation,
            info, sizeof(buffer), &got);
        if (status == STATUS_BUFFER_OVERFLOW || status == STATUS_BUFFER_TOO_SMALL) continue;
        if (status == STATUS_NO_MORE_ENTRIES) {
            status = STATUS_SUCCESS;
            break;
        }
        if (status != STATUS_SUCCESS) break;
        chars = info->NameLength / sizeof(WCHAR);
        if (!chars || chars >= WH_MAX_NAME) continue;
        for (i = 0; i < chars; ++i) {
            WCHAR c = info->Name[i];
            if (c < L'0' || c > L'9') break;
            major[i] = c;
        }
        if (i != chars) continue;
        major[chars] = 0;
        status = WhOpenKey(&version, versions, major, FALSE);
        if (kmdfNotFound(status)) continue;
        if (status != STATUS_SUCCESS) break;
        status = kmdfMatchService(request, query, version);
        ZwClose(version);
        if (status != STATUS_SUCCESS) break;
    }
    ZwClose(versions);
    return status;
}

static NTSTATUS kmdfMatchInSystem(PVOID context)
{
    WH_KMDF_MATCH *request = context;
    WH_QUERY_OBJECT_NAME query;
    HANDLE key;
    NTSTATUS status = WhOpenServiceKey(&key, &request->CallerPath);
    if (status != STATUS_SUCCESS) {
        if (kmdfNativeOpenFailure(status)) return STATUS_SUCCESS;
        if (!request->Quiet) WhLog("host: KMDF service key open failed (%08x), refused\n", status);
        request->RefusalLogged = TRUE;
        return status;
    }
    query = (WH_QUERY_OBJECT_NAME)WhSystemRoutine("ObQueryNameString");
    status = query ? kmdfQueryObjectName(key, query, &request->KeyName) : STATUS_PROCEDURE_NOT_FOUND;
    if (status == STATUS_SUCCESS) status = kmdfQueryBasicName(key, &request->BasicName);
    if (status != STATUS_SUCCESS) {
        if (!request->Quiet) WhLog("host: KMDF service key name query failed (%08x), refused\n", status);
        request->RefusalLogged = TRUE;
    } else {
        KEY_BASIC_INFORMATION *basic = request->BasicName;
        ULONG chars = basic->NameLength / sizeof(WCHAR);
        BOOLEAN own = Wh600ServiceMatches(basic->Name, chars, L"WkWdf01000", 10, foldKmdfServiceChar);
        BOOLEAN ms = Wh600ServiceMatches(basic->Name, chars, L"Wdf01000", 8, foldKmdfServiceChar);
        request->LibraryNamed = (BOOLEAN)(own || ms);
        if ((own && WhKmdfBootRoute != WK_WDF_OWN) ||
            (ms && WhKmdfBootRoute != WK_WDF_MICROSOFT)) status = STATUS_ACCESS_DENIED;
        else status = kmdfMatchVersions(request, query);
    }
    ZwClose(key);
    return status;
}

/* Both the registry lookup and native fallback use the same counted path. */
static NTSTATUS kmdfServicePath(PUNICODE_STRING path, WH_KMDF_MATCH *request)
{
    NTSTATUS status;
    __try {
        USHORT bytes;
        PWCHAR buffer;
        if (!path) return STATUS_SUCCESS;
        buffer = path->Buffer;
        bytes = path->Length;
        if (!buffer || !bytes || bytes % sizeof(WCHAR)) return STATUS_SUCCESS;
        request->CallerPath.Buffer = WhAlloc(PagedPool, bytes);
        if (request->CallerPath.Buffer) {
            request->CallerPath.Length = request->CallerPath.MaximumLength = bytes;
            WhCopy(request->CallerPath.Buffer, buffer, bytes);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        WhFree(request->CallerPath.Buffer);
        request->CallerPath.Buffer = NULL;
        return STATUS_SUCCESS;
    }
    status = request->CallerPath.Buffer ? WhRunInSystem(kmdfMatchInSystem, request) :
        STATUS_INSUFFICIENT_RESOURCES;
    if (status != STATUS_SUCCESS) {
        if (!request->RefusalLogged && !request->Quiet)
            WhLog("host: KMDF service lookup failed (%08x)\n", status);
        status = NT_SUCCESS(status) ? STATUS_UNSUCCESSFUL : status;
    } else if (request->Service && request->Quiet) {
        /* The probe only asks whether a library is named; the hosted
         * lookup that follows refuses and logs as at 6.00. */
    } else if (request->Service) {
        if (!request->Matched) {
            WhLog("host: KMDF library %S named through a key that is not its service key, refused\n",
                request->Service);
            status = STATUS_ACCESS_DENIED;
        } else if (request->ServiceChars >= WH_MAX_NAME) {
            WhLog("host: KMDF library %S has a service name of %u characters, more than the host keeps, refused\n",
                request->Service, request->ServiceChars);
            status = STATUS_ACCESS_DENIED;
        }
    }
    return status;
}

static void kmdfFreeMatch(WH_KMDF_MATCH *request)
{
    WhFree(request->CallerPath.Buffer);
    WhFree(request->KeyName);
    WhFree(request->BasicName);
    WhFree(request->Service);
}

static WH_DRIVER *driverForKmdfService(PCWSTR service)
{
    WH_DRIVER *driver;
    ULONG length = (ULONG)WhWcsLen(service);
    KIRQL old;
    /* Published records and their names survive the mapping. */
    KeAcquireSpinLock(&WhGlobalLock, &old);
    driver = WhDrivers;
    KeReleaseSpinLock(&WhGlobalLock, old);
    for (; driver; driver = driver->Next)
        if (Wh600ServiceMatches(service, length, driver->Service,
            (ULONG)WhWcsLen(driver->Service), foldKmdfServiceChar)) return driver;
    return NULL;
}

static NTSTATUS kmdfImagePath(HANDLE key, const KEY_BASIC_INFORMATION *name,
    PCWSTR service, PWCHAR path, ULONG capacity)
{
    static const WCHAR root[] = L"\\SystemRoot\\";
    static const WCHAR prefix[] = L"System32\\Drivers\\";
    static const WCHAR suffix[] = L".sys";
    WCHAR value[260];
    ULONG bytes = sizeof(value) - sizeof(WCHAR), type, chars, i;
    PCWSTR relative;
    NTSTATUS status = WhQueryValue(key, L"ImagePath", &type, value, &bytes);
    if (status == STATUS_OBJECT_NAME_NOT_FOUND) {
        ULONG prefixBytes = sizeof(prefix) - sizeof(WCHAR);
        if (name->NameLength > sizeof(value) - prefixBytes - sizeof(suffix))
            return STATUS_NAME_TOO_LONG;
        WhCopy(value, prefix, prefixBytes);
        WhCopy(value + prefixBytes / sizeof(WCHAR), name->Name, name->NameLength);
        WhCopy(value + (prefixBytes + name->NameLength) / sizeof(WCHAR), suffix, sizeof(suffix));
    } else {
        if (!NT_SUCCESS(status)) return status;
        if ((type != REG_SZ && type != REG_EXPAND_SZ) || bytes % sizeof(WCHAR))
            return STATUS_INVALID_PARAMETER;
        chars = bytes / sizeof(WCHAR);
        if (chars && !value[chars - 1]) --chars;
        if (!chars) return STATUS_INVALID_PARAMETER;
        for (i = 0; i < chars; ++i)
            if (!value[i]) return STATUS_INVALID_PARAMETER;
        value[chars] = 0;
    }
    relative = WhKmdfLiteralPath(value);
    if (!relative) {
        WhLog("host: Microsoft KMDF service %S ImagePath has an unsupported variable or invalid SystemRoot suffix\n",
            service);
        return STATUS_INVALID_PARAMETER;
    }
    if (relative == value && (value[0] == L'\\' || value[1] == L':')) {
        if (WhWcsLen(value) >= capacity) return STATUS_NAME_TOO_LONG;
        WhWcsCopy(path, value, capacity);
    } else {
        if (WhWcsLen(relative) + sizeof(root) / sizeof(WCHAR) > capacity)
            return STATUS_NAME_TOO_LONG;
        WhWcsCopy(path, root, capacity);
        WhWcsAppend(path, relative, capacity);
    }
    return STATUS_SUCCESS;
}

static NTSTATUS loadKmdfService(const WH_KMDF_MATCH *match)
{
    static const WCHAR prefix[] = L"\\Driver\\";
    PUNICODE_STRING registryPath = match->KeyName;
    const KEY_BASIC_INFORMATION *name = match->BasicName;
    WH_DRIVER *driver;
    BOOLEAN first;
    WCHAR value[280];
    HANDLE key;
    KIRQL old;
    NTSTATUS status;
    if (name->NameLength >= WH_MAX_NAME * sizeof(WCHAR)) return STATUS_NAME_TOO_LONG;
    driver = driverForKmdfService(match->Service);
    first = (BOOLEAN)(driver == NULL);
    if (driver) {
        KeAcquireSpinLock(&WhGlobalLock, &old);
        if (!driver->KmdfLibrary || driver->Ready) status = STATUS_IMAGE_ALREADY_LOADED;
        else if (driver->Unload.Phase == WH_UNLOAD_UNMAPPED) status = STATUS_SUCCESS;
        else if (driver->Unload.Phase == WH_UNLOAD_RESIDENT && !NT_SUCCESS(driver->Status))
            status = driver->Status;
        else status = STATUS_DEVICE_BUSY;
        KeReleaseSpinLock(&WhGlobalLock, old);
        if (!NT_SUCCESS(status)) return status;
    }
    status = WhOpenServiceKey(&key, registryPath);
    if (!NT_SUCCESS(status)) return status;
    __try {
        status = WhKmdfBootRoute == WK_WDF_OWN ?
            WhKmdfOwnPath(TRUE, value, sizeof(value) / sizeof(WCHAR)) :
            kmdfImagePath(key, name, match->Service, value, sizeof(value) / sizeof(WCHAR));
        if (NT_SUCCESS(status) && first) {
            SIZE_T pathChars = registryPath->Length / sizeof(WCHAR) + 1;
            SIZE_T nameChars = (name->NameLength + sizeof(prefix)) / sizeof(WCHAR);
            driver = WhAlloc(NonPagedPool, sizeof(*driver) + (pathChars + nameChars) * sizeof(WCHAR));
            if (driver) {
                PWCHAR pathBuffer = (PWCHAR)(driver + 1);
                PWCHAR nameBuffer = pathBuffer + pathChars;
                WhWcsCopy(driver->Service, match->Service, WH_MAX_NAME);
                WhCopy(pathBuffer, registryPath->Buffer, registryPath->Length);
                pathBuffer[pathChars - 1] = 0;
                driver->RegistryPath = *registryPath;
                driver->RegistryPath.Buffer = pathBuffer;
                driver->RegistryPath.MaximumLength = registryPath->Length < 0xfffe ?
                    (USHORT)(registryPath->Length + sizeof(WCHAR)) : registryPath->Length;
                WhCopy(nameBuffer, prefix, sizeof(prefix) - sizeof(WCHAR));
                WhCopy(nameBuffer + sizeof(prefix) / sizeof(WCHAR) - 1, name->Name, name->NameLength);
                nameBuffer[nameChars - 1] = 0;
                RtlInitUnicodeString(&driver->DriverName, nameBuffer);
                driver->KmdfLibrary = TRUE;
                driver->Unload.Phase = WH_UNLOAD_UNMAPPED;
            } else status = STATUS_INSUFFICIENT_RESOURCES;
        }
        if (NT_SUCCESS(status)) {
            /* Reload keeps the first service key's object name. */
            KeAcquireSpinLock(&WhGlobalLock, &old);
            WhUnloadReloadBegin(&driver->Unload);
            KeReleaseSpinLock(&WhGlobalLock, old);
            __try {
                status = loadGeneration(driver, key, value, first);
            } __finally {
                KeAcquireSpinLock(&WhGlobalLock, &old);
                if (driver->Unload.Phase == WH_UNLOAD_RELOADING) {
                    /* A failure before publishing the object left no new mapping. */
                    WhUnloadReloadEnd(&driver->Unload, FALSE);
                    KeReleaseSpinLock(&WhGlobalLock, old);
                    if (first) WhFree(driver);
                } else KeReleaseSpinLock(&WhGlobalLock, old);
            }
        }
    } __finally {
        ZwClose(key);
    }
    return status;
}

typedef struct {
    const WH_KMDF_MATCH *Match;
    BOOLEAN Unload, Admitted;
} WH_KMDF_REQUEST;

static NTSTATUS kmdfHostedInSystem(PVOID context)
{
    WH_KMDF_REQUEST *request = context;
    PVOID owner = hostNewOwner;
    NTSTATUS status;

    /* The caller holds admission. A hosted entry point on this worker may
     * bind another library without waiting on that same admission. */
    hostNewOwner = KeGetCurrentThread();
    __try {
        if (request->Unload) {
            WH_DRIVER *driver = driverForKmdfService(request->Match->Service);
            status = driver && driver->KmdfLibrary ?
                unloadHostedService((PVOID)driver->Service) : STATUS_ACCESS_DENIED;
        } else {
            status = loadKmdfService(request->Match);
            if (NT_SUCCESS(status) && request->Admitted) WhXpFlushReinit();
        }
    } __finally {
        hostNewOwner = owner;
    }
    return status;
}

typedef struct {
    WH_DRIVER_SERVICE Routine;
    PUNICODE_STRING Path;
    BOOLEAN Raised;
    NTSTATUS Code;
} WH_NATIVE_DRIVER_REQUEST;

static NTSTATUS kmdfNativeInSystem(PVOID context)
{
    WH_NATIVE_DRIVER_REQUEST *request = context;
    NTSTATUS status;

    /* Finish the worker so the waiting caller can raise the same code. */
    __try {
        status = request->Routine(request->Path);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        request->Code = (NTSTATUS)GetExceptionCode();
        request->Raised = TRUE;
        status = request->Code;
    }
    return status;
}

/* Below 6.00 on NT 3.1 to 4.0 (record 0086, section 5): does the path name
 * a KMDF library's service? Asked without admission and without logging;
 * the hosted lookup under admission decides again. Every other service
 * keeps going to the system's routine, as before. */
static BOOLEAN kmdfLibraryNamed(PUNICODE_STRING path, KIRQL irql)
{
    WH_KMDF_MATCH probe = {0};
    BOOLEAN named;
    if (irql > APC_LEVEL || WhNtVersion >= 0x0500) return FALSE;
    probe.Quiet = TRUE;
    (void)kmdfServicePath(path, &probe);
    /* A library name refused for the other route is refused hosted too. */
    named = (BOOLEAN)(probe.Service != NULL || probe.LibraryNamed);
    kmdfFreeMatch(&probe);
    return named;
}

/* ownTable: the call comes from the own route's host table (WhKmdfOwnLoadImage),
 * which is served at every WDM level and never goes to the system's routine. */
static NTSTATUS kmdfDriverService(PUNICODE_STRING path, BOOLEAN unload, BOOLEAN ownTable)
{
    WH_KMDF_MATCH match = {0};
    WH_KMDF_REQUEST request;
    WH_NATIVE_DRIVER_REQUEST native;
    NTSTATUS status = STATUS_SUCCESS;
    BOOLEAN admitted = FALSE;
    BOOLEAN nativeInFlight = FALSE;
    BOOLEAN marked = FALSE;
    KIRQL old;
    BOOLEAN callerHoldsPnp = FALSE;
    KIRQL irql = KeGetCurrentIrql();
    BOOLEAN level600 = (BOOLEAN)(WhApproximate600 && WhSystemLevel == WH_LEVEL_600);
    BOOLEAN hosted = (BOOLEAN)(ownTable || level600);

    /* A KMDF library is hosted at every level: the system cannot load it. */
    if (!hosted) hosted = kmdfLibraryNamed(path, irql);

    /* HOSTCTL uses the same admission for the entire registry update.
     * Keep it through the lookup and any hosted dispatch. */
    if (hosted) {
        if (irql > APC_LEVEL) {
            WhLog("host: KMDF service call above APC_LEVEL, refused\n");
            return unload ? STATUS_ACCESS_DENIED : STATUS_INVALID_DEVICE_STATE;
        }
        callerHoldsPnp = WhPnpHeldByMe();
        if (hostNewOwner != KeGetCurrentThread()) {
            status = WhWaitHostLock(&hostNewLock, TRUE, callerHoldsPnp);
            if (status != STATUS_SUCCESS) {
                if (status == STATUS_INVALID_DEVICE_STATE)
                    WhLog("host: KMDF service call while a host lock owner is outside, admission busy\n");
                return unload ? STATUS_ACCESS_DENIED : STATUS_DEVICE_BUSY;
            }
            hostNewOwner = KeGetCurrentThread();
            admitted = TRUE;
        }
    }
    native.Raised = FALSE;
    __try {
        __try {
            if (hosted)
                status = kmdfServicePath(path, &match);
            if (status != STATUS_SUCCESS) {
                if (unload) status = STATUS_ACCESS_DENIED;
            } else if (match.Service && !unload && !level600 && WhKmdfBootRoute == WK_WDF_MICROSOFT) {
                /* Microsoft's framework imports names the host gives only at
                 * 6.00 (KeRevertToUserAffinityThread; 1.11 also the Etw and
                 * system-wake names): refused here, never left to the system. */
                WhLog("host: Microsoft KMDF library %S needs the WDM 6.00 option (WdmApproximate 2), refused\n",
                    match.Service);
                status = STATUS_NOT_SUPPORTED;
            } else if (match.Service) {
                request.Match = &match;
                request.Unload = unload;
                request.Admitted = admitted;
                status = callerHoldsPnp && (unload || irql != PASSIVE_LEVEL || !systemProcess()) ?
                    STATUS_DEVICE_BUSY : WhRunInSystem(kmdfHostedInSystem, &request);
                if (unload && !NT_SUCCESS(status)) status = STATUS_ACCESS_DENIED;
            } else if (ownTable) {
                /* The private service key is absent or is not the library's. */
                WhLog("host: own framework service key absent or not the library's, refused\n");
                status = STATUS_OBJECT_NAME_NOT_FOUND;
            } else if (match.CallerPath.Buffer) {
                /* Keep HOSTCTL from changing the key before the system opens it. */
                KeAcquireSpinLock(&WhGlobalLock, &old);
                ++kmdfNativeCalls;
                nativeInFlight = TRUE;
                KeReleaseSpinLock(&WhGlobalLock, old);
            }
        } __finally {
            if (admitted) {
                hostNewOwner = NULL;
                KeSetEvent(&hostNewLock, IO_NO_INCREMENT, FALSE);
                wakeReloads();
            }
        }
        /* A native driver's entry point may itself need host admission. */
        if (status == STATUS_SUCCESS && !match.Service) {
            native.Routine = (WH_DRIVER_SERVICE)WhSystemRoutine(unload ? "ZwUnloadDriver" : "ZwLoadDriver");
            native.Path = match.CallerPath.Buffer ? &match.CallerPath : path;
            if (!native.Routine) status = STATUS_NOT_IMPLEMENTED;
            else if (match.CallerPath.Buffer && irql == APC_LEVEL)
                status = WhRunInSystem(kmdfNativeInSystem, &native);
            else {
                marked = WhHostOutsideBegin();
                status = native.Routine(native.Path);
            }
        }
    } __finally {
        WhHostOutsideEnd(marked);
        if (nativeInFlight) {
            KeAcquireSpinLock(&WhGlobalLock, &old);
            --kmdfNativeCalls;
            KeReleaseSpinLock(&WhGlobalLock, old);
        }
        kmdfFreeMatch(&match);
    }
    if (native.Raised) {
        typedef VOID (NTAPI *RAISE_STATUS)(NTSTATUS);
        RAISE_STATUS raise = (RAISE_STATUS)WhSystemRoutine("ExRaiseStatus");
        status = native.Code;
        if (raise) raise(status);
    }
    return status;
}

NTSTATUS NTAPI WhLoadKmdfDriver(PUNICODE_STRING path)
{
    return kmdfDriverService(path, FALSE, FALSE);
}

NTSTATUS NTAPI WhUnloadKmdfDriver(PUNICODE_STRING path)
{
    return kmdfDriverService(path, TRUE, FALSE);
}

/* LoadImage of the host table WDMHOST gives the own WDFLDR.SYS on NT 3.1 to 4.0
 * (record 0101, section 9; wkwdfldr.h). The private library service only,
 * as named under CurrentControlSet, hosted at every WDM level (the system
 * cannot load the own library). No UnloadImage: the library stays until shutdown.
 * Called by the loader at PASSIVE_LEVEL only (wdfldr.c WkLoadImage under
 * WkAtPassive); kmdfDriverService refuses above APC_LEVEL. */
NTSTATUS NTAPI WhKmdfOwnLoadImage(PUNICODE_STRING service, PVOID *handle)
{
    static const WCHAR own[] = WK_WDFLDR_SERVICES L"WkWdf01000";
    NTSTATUS status;
    if (!handle) return STATUS_INVALID_PARAMETER;
    *handle = NULL;
    if (WhKmdfBootRoute != WK_WDF_OWN) {
        status = STATUS_DEVICE_NOT_READY;
    } else if (!service || !service->Buffer || service->Length % sizeof(WCHAR)) {
        status = STATUS_OBJECT_NAME_NOT_FOUND;
    } else if (!Wh600ServiceMatches(service->Buffer, service->Length / sizeof(WCHAR), own,
            sizeof(own) / sizeof(WCHAR) - 1, foldKmdfServiceChar)) {
        WhLog("host: own framework load of %wZ refused: not the private library service\n", service);
        status = STATUS_OBJECT_NAME_NOT_FOUND;
    } else {
        status = kmdfDriverService(service, FALSE, TRUE);
    }
    WhLog("host: own framework library load at WDM level %x returned %08x\n", WhSystemLevel, status);
    /* The library's load, link or initialisation refused the own route; a
     * busy admission is not the library's failure. */
    if (!NT_SUCCESS(status) && status != STATUS_DEVICE_BUSY && WhKmdfBootRoute == WK_WDF_OWN)
        WhKmdfRouteRefused(status);
    return status;
}

/* Start phases a boot provider's request left when its deadline passed
 * (record 0035): the nodes with no driver matched again, then the PCI
 * functions of the loaded drivers started. Each phase's state and what it
 * waits for are in one record (hdefer.h): the retry parks a phase on the
 * resource it found busy, and only that resource's release makes it
 * runnable again. Under WhGlobalLock. */
static WH_DEFER deferred;

/* queue: phases a load needs, made runnable first. all: a request's take,
 * parked phases included; the worker takes only runnable ones. */
static ULONG takeDeferredStarts(ULONG queue, BOOLEAN all)
{
    KIRQL old;
    ULONG phases;
    KeAcquireSpinLock(&WhGlobalLock, &old);
    WhDeferQueue(&deferred, queue);
    phases = WhDeferTake(&deferred, all);
    KeReleaseSpinLock(&WhGlobalLock, old);
    return phases;
}

/* left: the taken phases not done. park: the retry's, which parks each on
 * what it found busy. */
static void leaveDeferredStarts(ULONG taken, ULONG left, BOOLEAN park)
{
    KIRQL old;
    if (!taken) return;
    KeAcquireSpinLock(&WhGlobalLock, &old);
    WhDeferLeave(&deferred, taken, taken & ~left, park);
    KeReleaseSpinLock(&WhGlobalLock, old);
}

void WhDeferredWant(ULONG phase, ULONG resource)
{
    KIRQL old;
    KeAcquireSpinLock(&WhGlobalLock, &old);
    WhDeferWant(&deferred, phase, resource);
    KeReleaseSpinLock(&WhGlobalLock, old);
}

void WhDeferredGot(ULONG phase, ULONG resource)
{
    KIRQL old;
    KeAcquireSpinLock(&WhGlobalLock, &old);
    WhDeferGot(&deferred, phase, resource);
    KeReleaseSpinLock(&WhGlobalLock, old);
}

BOOLEAN WhDeferredReleaseHeld(ULONG resource)
{
    return (BOOLEAN)(WhDeferRelease(&deferred, resource) != 0);
}

void WhDeferredRelease(ULONG resource)
{
    KIRQL old;
    BOOLEAN wake;
    KeAcquireSpinLock(&WhGlobalLock, &old);
    wake = (BOOLEAN)WhDeferRelease(&deferred, resource);
    KeReleaseSpinLock(&WhGlobalLock, old);
    if (wake) WhQueueReload();
}

/* After admission is released: the PnP worker runs the reloads and the
 * runnable deferred starts under admission (WhReloadDrivers). */
static void wakeReloads(void)
{
    WH_DRIVER *d;
    KIRQL old;
    BOOLEAN wake;
    KeAcquireSpinLock(&WhGlobalLock, &old);
    for (d = WhDrivers; d; d = d->Next)
        if (d->ReloadRequested && d->Unload.Phase == WH_UNLOAD_UNMAPPED) break;
    wake = (BOOLEAN)(d || WhDeferRunnable(&deferred));
    KeReleaseSpinLock(&WhGlobalLock, old);
    if (wake) WhQueueReload();
}

/* The PnP lock is held, so that no match is half done. A PCI function left
 * for its own driver is matched again whether or not that driver came. */
static void endReservation(void)
{
    KIRQL old;
    reserving = FALSE;
    KeAcquireSpinLock(&WhGlobalLock, &old);
    WhDeferQueue(&deferred, WH_DEFER_PCI);
    KeReleaseSpinLock(&WhGlobalLock, old);
}

/* The start phases after admission, in order; *phases keeps those not
 * done. With a deadline, each wait in them (the USB match refresh, the PnP
 * lock, the WINUSB presence probe) is bounded by it, recomputed just
 * before the wait, and work found expired is not begun even if its lock
 * is free. With TryPnp (the retry) each try names its phase, which asks
 * for the release of what it tries first. Admission held by the caller. */
static void hostNewPnp(ULONG *phases, const WH_DEADLINE *deadline)
{
    WH_DEADLINE phase;
    BOOLEAN tryOnly = (BOOLEAN)(deadline && deadline->TryPnp);
    if (deadline) phase = *deadline;
    else {
        phase.Start = 0;
        phase.Interval = 0;
        phase.TryPnp = FALSE;
    }
    if (*phases & WH_DEFER_NODES) {
        LARGE_INTEGER wait;
        BOOLEAN expired;
        PLARGE_INTEGER timeout = WhDeadlineWait(deadline, &wait, &expired);
        NTSTATUS refresh;
        if (expired) return;
        phase.Phase = WH_DEFER_NODES;
        /* A busy refresh or PnP lock leaves the nodes for later, not the
         * PCI pass, which needs neither the refresh nor this lock hold. */
        if (tryOnly) WhDeferredWant(WH_DEFER_NODES, WH_WAIT_REGISTRATION);
        refresh = WhUsbRefreshMatchesFor(timeout);
        if (tryOnly && refresh == STATUS_SUCCESS) WhDeferredGot(WH_DEFER_NODES, WH_WAIT_REGISTRATION);
        if (refresh == STATUS_SUCCESS && WhPnpLockBy(deadline ? &phase : NULL) == STATUS_SUCCESS) {
            __try {
                if (reserving && !holding) endReservation();
                WhNodeRetryNoDriver();
            } __finally {
                WhPnpUnlock();
            }
            *phases &= ~WH_DEFER_NODES;
        }
    }
    phase.Phase = WH_DEFER_PCI;
    if (WhShutdownBegun) *phases &= ~WH_DEFER_PCI;      /* no function is taken any more */
    if ((*phases & WH_DEFER_PCI) && WhPnpStartAllBy(deadline ? &phase : NULL) != STATUS_TIMEOUT)
        *phases &= ~WH_DEFER_PCI;
}

/* The runnable deferred starts under admission, every lock only tried and
 * no wait on a device (the PnP worker's rule): a phase not done is parked
 * on what it found busy, whose release brings it back. */
static void retryDeferredStarts(void)
{
    WH_DEADLINE retry;
    HANDLE root, drivers;
    ULONG taken = takeDeferredStarts(0, FALSE), phases = taken;
    if (!taken) return;
    retry.Start = 0;
    retry.Interval = 0;
    retry.TryPnp = TRUE;
    retry.Phase = 0;
    __try {
        hostNewPnp(&phases, &retry);
    } __finally {
        leaveDeferredStarts(taken, phases, TRUE);
    }
    /* The request reported before these starts were done. */
    if (!phases && NT_SUCCESS(WhOpenKey(&root, NULL, WhHostRegistryPath.Buffer, FALSE))) {
        if (NT_SUCCESS(WhOpenKey(&drivers, root, L"Drivers", FALSE))) {
            reportAll(drivers);
            ZwClose(drivers);
        }
        ZwClose(root);
    }
}

/* Called by the PnP worker with no PnP lock. An existing boot load
 * will wake the worker after it releases hostNewLock. */
void WhReloadDrivers(void)
{
    LARGE_INTEGER zero;
    WH_DRIVER *d;
    HANDLE root = NULL;
    BOOLEAN retry = FALSE;
    zero.QuadPart = 0;
    if (KeWaitForSingleObject(&hostNewLock, Executive, KernelMode, FALSE, &zero) != STATUS_SUCCESS) return;
    hostNewOwner = KeGetCurrentThread();
    __try {
        for (d = WhDrivers; d; d = d->Next) {
            KIRQL old;
            BOOLEAN load;
            KeAcquireSpinLock(&WhGlobalLock, &old);
            load = (BOOLEAN)(d->ReloadRequested && WhUnloadReloadBegin(&d->Unload));
            if (load) d->ReloadRequested = FALSE;
            KeReleaseSpinLock(&WhGlobalLock, old);
            if (load) {
                HANDLE key;
                WCHAR value[260];
                ULONG bytes = sizeof(value) - sizeof(WCHAR), type;
                NTSTATUS status = STATUS_OBJECT_NAME_NOT_FOUND;
                __try {
                    if (!root) {
                        status = WhOpenKey(&root, NULL, WhHostRegistryPath.Buffer, FALSE);
                        if (NT_SUCCESS(status)) WhLevelBegin(root);
                        else root = NULL;
                    }
                    if (root && NT_SUCCESS(WhOpenKey(&key, NULL, d->RegistryPath.Buffer, FALSE))) {
                        __try {
                            status = WhQueryValue(key, L"ImagePath", &type, value, &bytes);
                            if (NT_SUCCESS(status)) {
                                value[bytes / sizeof(WCHAR)] = 0;
                                status = STATUS_UNSUCCESSFUL;
                                status = loadGeneration(d, key, value, FALSE);
                                if (NT_SUCCESS(status)) retry = TRUE;
                            }
                            report(key, status, 0);
                        } __finally {
                            ZwClose(key);
                        }
                    }
                } __finally {
                    KeAcquireSpinLock(&WhGlobalLock, &old);
                    d->Status = status;
                    WhUnloadReloadEnd(&d->Unload, FALSE);
                    KeReleaseSpinLock(&WhGlobalLock, old);
                }
            }
        }
        WhXpFlushReinit();
        retryDeferredStarts();
    } __finally {
        __try {
            if (root) {
                WhLevelEnd();
                ZwClose(root);
            }
        } __finally {
            hostNewOwner = NULL;
            KeSetEvent(&hostNewLock, IO_NO_INCREMENT, FALSE);
            if (retry) WhQueueReloadRetry();
            wakeReloads();
        }
    }
}

static ULONG bootValue(HANDLE root, PCWSTR name)
{
    ULONG value = 0, bytes = 4, type;
    if (!NT_SUCCESS(WhQueryValue(root, name, &type, &value, &bytes)) || type != REG_DWORD || bytes != 4) return 0;
    return value;
}

static void hostEventInit(PUNICODE_STRING registryPath)
{
    static const WK_EVLOG_ENV env = {
        hostEventTime, hostEventLock, hostEventUnlock, hostEventLoad,
        hostEventStore, hostEventLost, hostEventMirror, NULL
    };
    OBJECT_ATTRIBUTES attributes;
    HANDLE key;
    ULONG level = 0, mirror = 0;

    eventTickIncrement = KeQueryTimeIncrement();
    InitializeObjectAttributes(&attributes, registryPath, OBJ_CASE_INSENSITIVE, NULL, NULL);
    if (NT_SUCCESS(ZwOpenKey(&key, KEY_QUERY_VALUE, &attributes))) {
        level = bootValue(key, L"LogLevel");
        mirror = bootValue(key, L"LogMirror");
        ZwClose(key);
    }
    WkEvLogInit(&env, level, mirror);
}

/* Use the performance counter so adjustments to the system clock
 * cannot shorten or extend either boot wait. */
static ULONG elapsedMs(LARGE_INTEGER began, LARGE_INTEGER frequency)
{
    LARGE_INTEGER now = KeQueryPerformanceCounter(NULL);
    LONGLONG delta, ms;
    if (frequency.QuadPart <= 0 || now.QuadPart <= began.QuadPart) return 0;
    /* Whole milliseconds, floor(delta * 1000 / frequency), without the
     * product overflowing: the quotient and the remainder apart. */
    delta = now.QuadPart - began.QuadPart;
    ms = delta / frequency.QuadPart;
    if (ms >= (LONGLONG)0xFFFFFFFFUL / 1000) return 0xFFFFFFFFUL;
    ms = ms * 1000 + delta % frequency.QuadPart * 1000 / frequency.QuadPart;
    return ms >= (LONGLONG)0xFFFFFFFFUL ? 0xFFFFFFFFUL : (ULONG)ms;
}

/* Both entry paths hold hostNewLock. A provider request can use the
 * remainder of the initial budget if it loaded more drivers. */
static void bootDiskWait(ULONG preset)
{
    static LARGE_INTEGER began, frequency;
    static ULONG total;
    ULONG now, step;
    int result;
    KEVENT never;
    LARGE_INTEGER wait;
    if (!total) {
        began = KeQueryPerformanceCounter(&frequency);
        total = preset;
        WhLog("host: USB boot disk wait (%u ms)\n", total);
    }
    KeInitializeEvent(&never, NotificationEvent, FALSE);
    for (;;) {
        now = frequency.QuadPart > 0 ? elapsedMs(began, frequency) : total;
        result = WhBootDiskResult(total, now, WhBootStorageArrived());
        if (result != WH_BOOT_DISK_WAIT) break;
        step = total - now < 50 ? total - now : 50;
        wait.QuadPart = -WK_S64C(10) * 1000 * (LONGLONG)step;
        KeWaitForSingleObject(&never, Executive, KernelMode, FALSE, &wait);
    }
    WhLog("host: USB boot %s (%u ms)\n",
          result == WH_BOOT_DISK_STARTED ? "storage started" : "disk timeout", now);
}

/* The ordinary tree policy only sees work the host knows about. */
static void bootWait(HANDLE root)
{
    ULONG disk = WhBootDiskBudget(bootValue(root, L"BootDiskWaitMs"));
    ULONG quiet, total;
    ULONG now = 0, last = 0, made, seen, step;
    BOOLEAN pending;
    KEVENT never;
    LARGE_INTEGER began, frequency, wait;
    if (disk) { bootDiskWait(disk); return; }
    quiet = bootValue(root, L"BootQuietMs");
    total = bootValue(root, L"BootWaitMs");
    if (!quiet || !total) return;
    KeInitializeEvent(&never, NotificationEvent, FALSE);
    began = KeQueryPerformanceCounter(&frequency);
    seen = WhNodesMade(&pending);
    while (!WhBootWaitDone(quiet, total, 0, last, now, pending)) {
        step = total - now < 50 ? total - now : 50;
        wait.QuadPart = -WK_S64C(10) * 1000 * (LONGLONG)step;
        KeWaitForSingleObject(&never, Executive, KernelMode, FALSE, &wait);
        now = elapsedMs(began, frequency);
        made = WhNodesMade(&pending);
        if (made != seen || pending) { seen = made; last = now; }
    }
    WhLog("host: waited %u ms for the tree (%s)\n", now, now >= total ? "the total" : "quiet");
}

/* Every driver under Drivers that is not loaded: loaded under admission
 * (a driver is matched to a device
 * only once that entry has returned success, hostDriver's Ready), then,
 * under the PnP lock, the nodes with no driver matched again, the new drivers'
 * PCI functions started, and the wait (design record 0035, section 3). In
 * System process at PASSIVE_LEVEL. hostNewLock held by the caller. The
 * request's 120 s also bound the start phases: a PnP owner can enter a
 * callback that waits for the requesting driver after the request passed
 * its last mark check, so the request gives up instead of waiting on it.
 * The drivers stay loaded, and the phases not done, with those an earlier
 * request left, are queued for the retry under admission after this
 * request releases it; a request that loads nothing runs them too. */
static NTSTATUS hostNew(ULONG *loaded, const WH_SYSTEM_BOUND *bound)
{
    HANDLE root, drivers;
    ULONG index, phases, taken;
    BOOLEAN started = FALSE, startupEnded = FALSE;
    WH_DEADLINE deadline;
    NTSTATUS status, one;
    *loaded = 0;
    status = WhOpenKey(&root, NULL, WhHostRegistryPath.Buffer, FALSE);
    if (!NT_SUCCESS(status)) return status;
    status = WhOpenKey(&drivers, root, L"Drivers", FALSE);
    if (!NT_SUCCESS(status)) { ZwClose(root); return status == STATUS_OBJECT_NAME_NOT_FOUND ? STATUS_SUCCESS : status; }
    __try {
        WhLevelBegin(root);
        WhXpBeginStartup();
        __try {
            for (index = 0;; ++index) {
                UCHAR buffer[sizeof(KEY_BASIC_INFORMATION) + 2 * WH_MAX_NAME];
                KEY_BASIC_INFORMATION *info = (KEY_BASIC_INFORMATION *)buffer;
                WCHAR service[WH_MAX_NAME];
                ULONG got, n;
                one = ZwEnumerateKey(drivers, index, KeyBasicInformation, info, sizeof(buffer), &got);
                if (one == STATUS_NO_MORE_ENTRIES) break;
                if (!NT_SUCCESS(one) || info->NameLength / 2u >= WH_MAX_NAME) {
                    /* A name too long for a service is not one the host loads. */
                    if (NT_SUCCESS(status)) status = NT_SUCCESS(one) ? STATUS_NAME_TOO_LONG : one;
                    if (!NT_SUCCESS(one) && one != STATUS_BUFFER_OVERFLOW) break;
                    continue;
                }
                n = info->NameLength / 2u;
                WhCopy(service, info->Name, n * 2);
                service[n] = 0;
                if (WhDriverByService(service)) continue;
                one = hostDriver(drivers, service);
                if (!NT_SUCCESS(one) && NT_SUCCESS(status)) status = one;
                if (NT_SUCCESS(one) && WhDriverByService(service) && WhDriverByService(service)->Ready) ++*loaded;
            }
            WhXpBeforeStart();
            /* The end of a hold matches again whatever was loaded: a device can
             * have waited for a driver that did not come. */
            taken = phases = takeDeferredStarts(*loaded || (reserving && !holding) ? WH_DEFER_ALL : 0, TRUE);
            if (phases) {
                deadline.Start = bound ? bound->Start : 0;
                deadline.Interval = bound ? bound->Interval : 0;
                deadline.TryPnp = FALSE;
                deadline.Phase = 0;
                __try {
                    hostNewPnp(&phases, bound ? &deadline : NULL);
                } __finally {
                    leaveDeferredStarts(taken, phases, FALSE);
                }
                started = (BOOLEAN)!phases;
                if (!started) {
                    WhLog("host: boot provider's request: deadline reached before the PnP lock, device starts queued\n");
                    if (NT_SUCCESS(status)) status = STATUS_INVALID_DEVICE_STATE;
                }
            }
            /* Reinitialization routines queued during the load run once the
             * new drivers' devices are started, before the report. */
            startupEnded = TRUE;
            WhXpEndStartup();
            if (taken) reportAll(drivers);
        } __finally {
            if (!startupEnded) WhXpEndStartup();
            WhLevelEnd();
        }
        if (started) bootWait(root);
    } __finally {
        ZwClose(drivers);
        ZwClose(root);
    }
    WhLog("host: boot provider's request: %u driver(s) loaded (%x)\n", *loaded, status);
    return status;
}

/* A marked PnP owner may be waiting for this request even if admission
 * is free. Wait out the mark before starting work that can need PnP. */
static NTSTATUS hostNewInSystem(PVOID context)
{
    WH_SYSTEM_BOUND bound;
    KEVENT pause;
    LARGE_INTEGER wait;
    NTSTATUS status;
    if (hostNewOwner == KeGetCurrentThread() || WhPnpHeldByMe()) return STATUS_INVALID_DEVICE_STATE;
    KeInitializeEvent(&pause, NotificationEvent, FALSE);
    bound.Start = systemTick();
    bound.Interval = WK_S64C(120) * 10000000;
    for (;;) {
        systemTimeout(&bound, &wait);
        if (!wait.QuadPart) break;
        if (wait.QuadPart < -WK_S64C(100000)) wait.QuadPart = -WK_S64C(100000);
        if (WhHostOutside()) {
            KeWaitForSingleObject(&pause, Executive, KernelMode, FALSE, &wait);
            continue;
        }
        status = KeWaitForSingleObject(&hostNewLock, Executive, KernelMode, FALSE, &wait);
        if (status == STATUS_TIMEOUT) continue;
        if (status != STATUS_SUCCESS) return status;
        __try {
            if (WhHostOutside()) continue;
            hostNewOwner = KeGetCurrentThread();
            /* No request gets between the end of the hold and the late load. */
            if (holdOwner == KeGetCurrentThread()) holding = FALSE;
            return hostNew(context, &bound);
        } __finally {
            hostNewOwner = NULL;
            KeSetEvent(&hostNewLock, IO_NO_INCREMENT, FALSE);
            wakeReloads();
        }
    }
    WhLog("host: boot provider's request: admission unavailable for 120 s, refused\n");
    return STATUS_INVALID_DEVICE_STATE;
}

/* --------------------------------------------- the drivers held back (record 0190) */

static BOOLEAN softwareLoaded(void)
{
    HANDLE key;
    if (!NT_SUCCESS(WhOpenKey(&key, NULL, L"\\Registry\\Machine\\SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion", FALSE)))
        return FALSE;
    ZwClose(key);
    return TRUE;
}

/* Ends the hold: the drivers left are loaded and their devices started as
 * for a boot provider's request, under the same admission and locks. Starts
 * its deadline leaves are the retry worker's; without admission it asks again. */
static VOID NTAPI holdThread(PVOID context)
{
    KEVENT never;
    LARGE_INTEGER wait, began, frequency;
    ULONG waited = 0, loaded = 0;
    int step;
    NTSTATUS status;
    (void)context;
    KeInitializeEvent(&never, NotificationEvent, FALSE);
    wait.QuadPart = -WK_S64C(10) * 1000 * (LONGLONG)WH_HOLD_STEP_MS;
    began = KeQueryPerformanceCounter(&frequency);
    while ((step = WhHoldStep(WhShutdownBegun, softwareLoaded(), waited)) == WH_HOLD_WAIT) {
        KeWaitForSingleObject(&never, Executive, KernelMode, FALSE, &wait);
        waited = elapsedMs(began, frequency);
    }
    if (step != WH_HOLD_STOP) {
        WhLog(step == WH_HOLD_LETTERS ? "host: Windows has given the drive letters: the other drivers follow (%u ms)\n" :
              "host: no SOFTWARE hive after %u ms: the other drivers follow\n", waited);
        holdOwner = KeGetCurrentThread();
        while ((status = hostNewInSystem(&loaded)) != STATUS_SUCCESS && holding && !WhShutdownBegun)
            KeWaitForSingleObject(&never, Executive, KernelMode, FALSE, &wait);
        WhLog("host: %u other driver(s) loaded (%x)\n", loaded, status);
        if (reserving && !holding) {        /* the load did not get to the devices */
            KIRQL old;
            KeAcquireSpinLock(&WhGlobalLock, &old);
            WhDeferQueue(&deferred, WH_DEFER_NODES);
            KeReleaseSpinLock(&WhGlobalLock, old);
            WhQueueReload();
        }
        /* WINUSB tells of a device once: only now can each find its driver. */
        if (!WhShutdownBegun) WhUsbBridgeStart();
    }
    PsTerminateSystemThread(STATUS_SUCCESS);
}

/* Before the first driver is loaded. Without its thread the others stay
 * out: loaded now, a disk's would move the drive letters. */
static void holdBegin(HANDLE root)
{
    HANDLE thread, key;
    NTSTATUS status;
    if (!WhHoldWanted(WhNtVersion, bootValue(root, L"Start"), softwareLoaded())) return;
    holding = reserving = holdBridge = TRUE;
    /* Devices\<key>\Device Parameters, from earlier starts; what an INF sets
     * at the device's next start: Drivers\<name>\AddReg\<ID>\Hardware. */
    holdFilters = WhAlloc(PagedPool, WH_HOLD_NAMES * sizeof(WCHAR));      /* kept: some kilobytes */
    if (holdFilters) {
        WhZero(holdFilters, WH_HOLD_NAMES * sizeof(WCHAR));
        if (NT_SUCCESS(WhOpenKey(&key, root, L"Devices", FALSE))) { filterNames(key, 2, FALSE); ZwClose(key); }
        if (NT_SUCCESS(WhOpenKey(&key, root, L"Drivers", FALSE))) { filterNames(key, 5, TRUE); ZwClose(key); }
    } else WhLog("host: no memory for the filters' names: filters wait as other drivers do\n");
    status = systemCreate ? systemCreate(&thread, THREAD_ALL_ACCESS, NULL, NULL, NULL, holdThread, NULL) :
                            STATUS_PROCEDURE_NOT_FOUND;
    if (NT_SUCCESS(status)) ZwClose(thread);
    else {
        holdBridge = FALSE;
        WhLog("host: no thread to wait for the drive letters (%x): only drivers for input are loaded\n", status);
    }
}

static NTSTATUS hostNewRequest(PIRP irp)
{
    ULONG loaded = 0;
    NTSTATUS status;
    irp->IoStatus.Information = 0;
    if (irp->RequestorMode != KernelMode || KeGetCurrentIrql() != PASSIVE_LEVEL) return STATUS_ACCESS_DENIED;
    if (hostNewOwner == KeGetCurrentThread() || WhPnpHeldByMe()) return STATUS_INVALID_DEVICE_STATE;
    status = WhRunInSystem(hostNewInSystem, &loaded);
    irp->IoStatus.Information = loaded;
    return status;
}

static NTSTATUS hostStart(PDRIVER_OBJECT driver, PUNICODE_STRING registryPath)
{
    UNICODE_STRING name, link;
    HANDLE root, drivers;
    ULONG i, index;
    NTSTATUS status;
    WhHostDriver = driver;
    KeInitializeSpinLock(&WhGlobalLock);
    WhHostRegistryPath.Length = registryPath->Length;
    WhHostRegistryPath.MaximumLength = registryPath->Length + 2;
    WhHostRegistryPath.Buffer = WhAlloc(NonPagedPool, WhHostRegistryPath.MaximumLength);
    if (!WhHostRegistryPath.Buffer) return STATUS_INSUFFICIENT_RESOURCES;
    WhCopy(WhHostRegistryPath.Buffer, registryPath->Buffer, registryPath->Length);
    for (i = 0; i < WhMajorFunctions(driver); ++i) driver->MajorFunction[i] = hostDispatch;
    WhLog("\nWINWDM host: %wZ at %p\n", registryPath, driver->DriverStart);
    status = WhFindSystemModules(driver);
    if (!NT_SUCCESS(status)) { WhLog("host: the kernel and the HAL not found -> %x\n", status); return status; }
    WhLogInit();
    WhLogKernelDebugger((const volatile BOOLEAN *)WhSystemRoutine("KdDebuggerEnabled"));
    WhAudioInit(registryPath);
    WhKmdfRouteStart();
    WhKernelInit();
    WhSecurityInit();
    WhLegacyTimerInit();
    WhXpVersionInit();
    WhXpFrameInit();
    WhXpMemoryInit();
    WhXpIdentityInit();
    WhXpDebuggerInit();
    WhDmaReserveInit(WhNtVersion);
    /* The affinity routines and the host's word, computed once after the
     * kernel's version and the processor count are known and before any
     * hosted image's entry runs (design record 0045, sections 3.1 and 3.3). */
    WhAffinityInit();
    WhWdm600Init();
    status = WhPortClsInit();
    if (!NT_SUCCESS(status)) return status;
    /* Without its thread no interface would be told of: the host does not
     * load. Nothing that runs on its own is left behind by a failure here. */
    status = WhWdmInit();
    if (!NT_SUCCESS(status)) { WhLog("host: no thread for interfaces' notices -> %x\n", status); return status; }
    RtlInitUnicodeString(&name, L"\\Device\\WdmHost");
    status = IoCreateDevice(driver, 0, &name, FILE_DEVICE_UNKNOWN, 0, FALSE, &control);
    if (!NT_SUCCESS(status)) { WhWdmExit(); return status; }
    status = WhMsiCreate(driver);
    if (!NT_SUCCESS(status)) { IoDeleteDevice(control); control = NULL; WhWdmExit(); return status; }
#ifdef WK_TEST_FAIL_AFTER_HELPER
    /* Keep the normal bus initialization path in this image as well. */
    {
        static volatile BOOLEAN failAfterHelper = TRUE;
        if (failAfterHelper) {
            WhLog("host: test failure after helper creation\n");
            status = STATUS_UNSUCCESSFUL;
        } else
            status = WhCreateBusDriver(hostDispatch);
    }
#else
    status = WhCreateBusDriver(hostDispatch);
#endif
    if (!NT_SUCCESS(status)) { WhMsiDelete(); IoDeleteDevice(control); control = NULL; WhWdmExit(); return status; }
    /* Nothing below fails the host's load. The per-processor flush's
     * threads of a multiprocessor NT 3.1 or 3.50 start here, as they run in
     * this image for the boot. Then the DPC capability (WhWdm600Init and
     * WhSmpFlushStart) and NT 3.1's region check (WhWdmInit) are known. */
    WhSmpFlushStart();
    WhKmdfRoutePublish();
    systemFactoryInit();
    /* Record 0183, section 4.2: after the factory, before any hosted driver. */
    WhTimerResInit(systemReady);
    /* Conversion keeps its serial worker and stack-only requests separate
     * from the factory that must remain available to create System callers. */
    if (WhNtVersion == 0x0350 || WhNtVersion == 0x0351) WhConvertedKeysInit();
    WhNt31ZwInit();
    if (WhNtVersion < 0x0500) {
        WH_WAIT_HANDLE olderWait = NULL;
        if (WhNtVersion == 0x0310) {
            olderWait = (WH_WAIT_HANDLE)WhDirectKernelRoutine("ZwWaitForSingleObject");
            if (!olderWait) olderWait = (WH_WAIT_HANDLE)WhNt31ZwWait();
        }
        WhTimerInit(WhNtVersion, (WH_CLOSE_HANDLE)WhResolveImport("ntoskrnl.exe", "ZwClose"), olderWait);
    }
    WhTickInit();
    WhBusInit();
    WkEvLogEvent(WK_EVLOG_HOST, WK_EVLOG_START, WK_EVLOG_INFO, 0, 0, 0, 0, 0);
    RtlInitUnicodeString(&link, L"\\DosDevices\\WDMHOST");
    IoCreateSymbolicLink(&link, &name);
    control->Flags &= ~DO_DEVICE_INITIALIZING;
    WhUsbBridgeInit();
    /* Early notice for thread signaling and the log (design record 0048). */
    status = IoRegisterShutdownNotification(control);
    WhShutdownNotificationStatus(status);
    if (!NT_SUCCESS(status)) WhLog("host: IoRegisterShutdownNotification -> %x\n", status);
    status = WhOpenKey(&root, NULL, WhHostRegistryPath.Buffer, FALSE);
    if (!NT_SUCCESS(status)) {
        /* No settings can be read; the initialized default tables apply. */
        WhMsiReady();
        return STATUS_SUCCESS;
    }
    WhInitInterfaces(root);
    WhWdm600Settings(root);
    WhConvertedKeysRemove();
    WhLevelBegin(root);
    WhMsiReady();
    holdBegin(root);
    if (NT_SUCCESS(WhOpenKey(&drivers, root, L"Drivers", FALSE))) {
        WhXpBeginStartup();
        for (index = 0;; ++index) {
            UCHAR buffer[sizeof(KEY_BASIC_INFORMATION) + 2 * WH_MAX_NAME];
            KEY_BASIC_INFORMATION *info = (KEY_BASIC_INFORMATION *)buffer;
            WCHAR service[WH_MAX_NAME];
            ULONG got, n;
            if (!NT_SUCCESS(ZwEnumerateKey(drivers, index, KeyBasicInformation, info, sizeof(buffer), &got))) break;
            n = info->NameLength / 2u < WH_MAX_NAME - 1 ? info->NameLength / 2u : WH_MAX_NAME - 1;
            WhCopy(service, info->Name, n * 2);
            service[n] = 0;
            if (!WhDriverByService(service)) hostDriver(drivers, service);
        }
        WhXpBeforeStart();
        /* Every driver is loaded before any device is started, so that a
         * child a bus driver reports finds its driver whatever the order the
         * drivers were installed in. */
        WhPnpStartAll();
        WhXpEndStartup();
        reportAll(drivers);
        ZwClose(drivers);
    }
    /* The drivers are loaded and their devices started: the mark goes. */
    WhLevelEnd();
    /* Before the class drivers of a boot start look for the ports. */
    if (WhDrivers) bootWait(root);
    ZwClose(root);
    if (!holdBridge) WhUsbBridgeStart();
    return STATUS_SUCCESS;
}

/* The start runs with hostNewLock held from before the control device is
 * there, so that no boot provider's request (WK_BOOT_IOCTL_HOST) runs
 * beside or before its own loading (design record 0035, section 3). */
NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registryPath)
{
    NTSTATUS status;
    hostEventInit(registryPath);
    /* Reference counts and lock protocols used by startup have no failure return. */
    if (!WhInterlockedInit()) {
        status = STATUS_NOT_SUPPORTED;
        WkEvLogEvent(WK_EVLOG_HOST, WK_EVLOG_FAIL, WK_EVLOG_ERROR, 1, (ULONG)status, 0, 0, 0);
        return status;
    }
    KeInitializeEvent(&hostNewLock, SynchronizationEvent, FALSE);
    hostNewOwner = KeGetCurrentThread();
    __try {
        status = hostStart(driver, registryPath);
        if (!NT_SUCCESS(status)) {
            WkEvLogEvent(WK_EVLOG_HOST, WK_EVLOG_FAIL, WK_EVLOG_ERROR, 1, (ULONG)status, 0, 0, 0);
            WhDmaReserveExit();
        }
    } __finally {
        hostNewOwner = NULL;
        KeSetEvent(&hostNewLock, IO_NO_INCREMENT, FALSE);
    }
    if (NT_SUCCESS(status)) wakeReloads();
    return status;
}
