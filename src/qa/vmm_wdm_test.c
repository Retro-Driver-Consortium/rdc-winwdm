/* Host test of the stage-2 WDM 1.10 services (src/kernel/vxd_wdm.c and
 * wdmsvc.c; design record 0005, sections 3.3 and 3.4), linked with the real
 * scheduler, objects and I/O manager, on a manual clock.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ucontext.h>
#include "vxd_host.h"
#include "wdm600.h"
#include "wdmsvc.h"
#include "wdremovedbg.h"
#include "wdmsd.h"

BOOLEAN WkVxd95MultiByte;                 /* vxd_ansi.c's */
static int failures, checks;
#define CHECK(c) do { ++checks; if (!(c)) { ++failures; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

#include "halbeep_test.h"

/* ---------------------------------------------------------- the platform */

static ULONG clockMs = 1000, vmmVersion = 0x0400;
static KIRQL maskIrql;
static ULONG masked;
static ULONG physicalPages;
static ULONGLONG pitTicks;
ULONGLONG WK_CDECL WkPlatPerformanceTicks(VOID) { CHECK(masked); return pitTicks; }
ULONG WkPlatPhysicalPages(VOID) { return physicalPages; }
ULONG WkPlat31VmmVersion(VOID) { return vmmVersion; }
static long blocksOut;
static int allocationsLeft = -1;       /* -1: no limit */
static char debugText[256];
static NTSTATUS raisedStatus;
static VOID NTAPI noteRaisedStatus(NTSTATUS status) { raisedStatus = status; }
PVOID Wk600LookupBase(const char *name)
{
    return !strcmp(name, "ExRaiseStatus") ? (PVOID)noteRaisedStatus : NULL;
}

static ULONG wdmLevel = WK_WDM_IMPLEMENTED;
ULONG WkPlat31WdmLevel(VOID) { return wdmLevel; }

ULONG WkPlatMilliseconds(VOID) { return clockMs; }
ULONGLONG WkPlatBootSystemTime(VOID) { return 125000000000000000ULL; }
VOID WkPlatRequestPass(VOID) { }
VOID WkPlatArmTimer(ULONG ms) { (void)ms; }
ULONG WkPlatDisable(VOID)
{
    ULONG old;
    if (beepActive) return beepTestDisable();
    old = masked;
    masked = 1;
    maskIrql = WkIrql;
    return old;
}
ULONG WkPlatTickCount(BOOLEAN *armed) { *armed = FALSE; return 0; }
BOOLEAN WkPlatHalt(ULONG token, BOOLEAN *clockAdvanced)
{
    (void)token;
    (void)clockAdvanced;
    return FALSE;
}
VOID WkPlatRestore(ULONG t)
{
    if (beepActive) beepTestRestore(t);
    else masked = t;
}
VOID WkPlatDebug(PCSTR text) { snprintf(debugText, sizeof(debugText), "%s", text); }
VOID WkRegCloseKey(ULONG_PTR value) { (void)value; }
static ULONG portValue = 0x44332211, portWrites, portLast;
ULONG WkPlatPortRead(USHORT port, ULONG width)
{
    if (beepActive) { CHECK(width == 1); return beepTestRead(port); }
    CHECK(port == 0x3f8);
    return width == 1 ? portValue & 0xff : width == 2 ? portValue & 0xffff : portValue;
}
VOID WkPlatPortWrite(USHORT port, ULONG width, ULONG value)
{
    if (beepActive) { CHECK(width == 1); beepTestWrite(port, (UCHAR)value); return; }
    CHECK(port == 0x3f8 && width);
    ++portWrites;
    portLast = value;
}

typedef struct { ucontext_t uc; void *stack; } CONTEXT_;
PVOID WkPlatNewContext(ULONG bytes, VOID (*entry)(VOID))
{
    CONTEXT_ *c = calloc(1, sizeof(*c));
    if (!c) return NULL;
    if (bytes) {
        c->stack = malloc(bytes + 65536);
        getcontext(&c->uc);
        c->uc.uc_stack.ss_sp = c->stack;
        c->uc.uc_stack.ss_size = bytes + 65536;
        c->uc.uc_link = NULL;
        makecontext(&c->uc, entry, 0);
    }
    return c;
}
ULONG_PTR WkPlatCurrentThread(VOID) { return 1; }
VOID WkPlatContextLimits(PVOID p, ULONG_PTR *low, ULONG_PTR *high)
{
    CONTEXT_ *c = p;
    *low = c ? (ULONG_PTR)c->stack : 0;
    *high = c && c->stack ? *low + c->uc.uc_stack.ss_size : 0;
}
VOID WkPlatFreeContext(PVOID p) { CONTEXT_ *c = p; if (!c) return; free(c->stack); free(c); }
VOID WkPlatSwitch(PVOID from, PVOID to) { swapcontext(&((CONTEXT_ *)from)->uc, &((CONTEXT_ *)to)->uc); }

PVOID WkPoolAllocate(SIZE_T n)
{
    if (!allocationsLeft) return NULL;
    if (allocationsLeft > 0) --allocationsLeft;
    ++blocksOut;
    return calloc(1, n);
}
VOID WkPoolFree(PVOID p) { if (p) { --blocksOut; free(p); } }
static int mdlsMade;
PMDL NTAPI WvIoAllocateMdl(PVOID address, ULONG length, BOOLEAN secondary, BOOLEAN charge, PIRP irp)
{
    static MDL mdl;
    (void)secondary; (void)charge; (void)irp;
    ++mdlsMade;
    mdl.StartVa = address;
    mdl.ByteCount = length;
    return &mdl;
}
VOID NTAPI WvIoFreeMdl(PMDL mdl) { (void)mdl; }
VOID NTAPI WvMmBuildMdlForNonPagedPool(PMDL mdl) { (void)mdl; }
VOID NTAPI wkMmUnlockPages(PMDL mdl) { (void)mdl; }
BOOLEAN WkMmLockMdl(PMDL mdl, BOOLEAN write) { (void)mdl; (void)write; return FALSE; }
VOID WkPnpInvalidateRelations(PDEVICE_OBJECT pdo, DEVICE_RELATION_TYPE type) { (void)pdo; (void)type; }
BOOLEAN WkUnicodeToAnsi(PCUNICODE_STRING s, PSTR t, ULONG bytes)
{
    ULONG i, n = s->Length / 2u;
    if (n + 1 > bytes) return FALSE;
    for (i = 0; i < n; ++i) t[i] = (char)s->Buffer[i];
    t[n] = 0;
    return TRUE;
}

static NTSTATUS descriptionStatus = STATUS_SUCCESS;
static const WCHAR description[] = { 'D', 'e', 'v', 0 };
static NTSTATUS NTAPI getProperty(PDEVICE_OBJECT pdo, ULONG property, ULONG bytes, PVOID buffer, PULONG needed)
{
    (void)pdo;
    CHECK(property == 0);              /* DevicePropertyDeviceDescription */
    if (!NT_SUCCESS(descriptionStatus)) return descriptionStatus;
    *needed = sizeof(description);
    if (bytes < sizeof(description)) return STATUS_BUFFER_TOO_SMALL;
    memcpy(buffer, description, sizeof(description));
    return STATUS_SUCCESS;
}

static PVOID findIn(const WK_EXPORT *table, const char *name)
{
    for (; table->Name; ++table) if (!strcmp(table->Name, name)) return table->Address;
    return NULL;
}
static ULONG bugCode, poolType, poolTag, poolSize;
static BOOLEAN hidePoolServices;
static PVOID NTAPI taggedPool(POOL_TYPE type, SIZE_T size, ULONG tag)
{
    poolType = (ULONG)type;
    poolTag = tag;
    poolSize = (ULONG)size;
    return WkPoolAllocate(size);
}
static VOID NTAPI bugCheck(ULONG code) { bugCode = code; }
static BOOLEAN hideBugCheckEx;
static ULONG powerBugChecks;
static VOID NTAPI powerBugCheck(ULONG code, ULONG_PTR a, ULONG_PTR b, ULONG_PTR c, ULONG_PTR d)
{
    ++powerBugChecks;
    CHECK(code == 0xa0 && a == 2 && b == 0x20078 && c == 0 && d == 0);
}
PVOID WkLoaderLookup(const char *module, const char *name)
{
    PVOID p;
    if (!strcmp(module, "hal.dll")) return !strcmp(name, "HalOnly") ? (PVOID)&portValue : NULL;
    if (!strcmp(name, "IoGetDeviceProperty")) return (PVOID)getProperty;
    if (!strcmp(name, "KeBugCheck")) return (PVOID)bugCheck;
    if (!strcmp(name, "KeBugCheckEx")) return hideBugCheckEx ? NULL : (PVOID)powerBugCheck;
    if (!strcmp(name, "ExAllocatePoolWithTag")) return hidePoolServices ? NULL : (PVOID)taggedPool;
    if (!strcmp(name, "ExFreePool")) return hidePoolServices ? NULL : (PVOID)WkPoolFree;
    if (!(p = findIn(WkSchedExports, name)) && !(p = findIn(WkObjectExports, name)) && !(p = findIn(WkIoExports, name)) &&
        !(p = findIn(WkControllerExports, name)) &&
        !(p = findIn(WkWdmExports, name))) p = findIn((const WK_EXPORT *)WkSvcExports, name);
    return p;
}
static PVOID find(const char *name)
{
    PVOID p = WkLoaderLookup("ntoskrnl.exe", name);
    if (!p) { printf("FAIL: export %s missing\n", name); exit(1); }
    return p;
}
#define CALL(type, name) ((type)find(name))

static WCHAR nameBuffers[8][64];
static UNICODE_STRING *uni(const char *text)
{
    static UNICODE_STRING strings[8];
    static int next;
    int k = next = (next + 1) % 8;
    size_t i;
    for (i = 0; text[i]; ++i) nameBuffers[k][i] = (WCHAR)text[i];
    nameBuffers[k][i] = 0;
    strings[k].Buffer = nameBuffers[k];
    strings[k].Length = (USHORT)(i * 2);
    strings[k].MaximumLength = (USHORT)(i * 2 + 2);
    return &strings[k];
}
static int wideIs(const UNICODE_STRING *s, const char *text)
{
    size_t i;
    if (s->Length != strlen(text) * 2 || s->MaximumLength != s->Length + 2 || s->Buffer[s->Length / 2]) return 0;
    for (i = 0; text[i]; ++i) if (s->Buffer[i] != (WCHAR)text[i]) return 0;
    return 1;
}

static VOID advance(ULONG ms)
{
    while (ms) {
        ULONG step = ms < 10 ? ms : 10;
        clockMs += step;
        ms -= step;
        WkSchedTick();
        WkSchedPass();
    }
}

static DRIVER_OBJECT driver;
static PDEVICE_OBJECT makeDevice(const char *name)
{
    PDEVICE_OBJECT device = NULL;
    CHECK(WvIoCreateDevice(&driver, 16, name ? uni(name) : NULL, FILE_DEVICE_UNKNOWN, 0, FALSE, &device) == STATUS_SUCCESS);
    return device;
}

/* ---------------------------------------------------------- remove locks */

typedef VOID (*LOCK_INIT)(PIO_REMOVE_LOCK, ULONG, ULONG, ULONG, ULONG);
typedef NTSTATUS (*LOCK_ACQUIRE)(PIO_REMOVE_LOCK, PVOID, PCSTR, ULONG, ULONG);
typedef VOID (*LOCK_RELEASE)(PIO_REMOVE_LOCK, PVOID, ULONG);
static struct {
    IO_REMOVE_LOCK Lock;
    WK_REMOVE_DEBUG Debug;
} checkedLock;
static ULONG_PTR removerRecord;
static int removed;

static VOID remover(PVOID context)
{
    PIO_REMOVE_LOCK lock = context;
    CHECK(CALL(LOCK_ACQUIRE, "IoAcquireRemoveLockEx")(lock, lock, "", 1, WK_REMOVE_CHECKED_SIZE)
        == STATUS_SUCCESS);
    removerRecord = (ULONG_PTR)checkedLock.Debug.Blocks;
    CALL(LOCK_RELEASE, "IoReleaseRemoveLockAndWaitEx")(lock, lock, WK_REMOVE_CHECKED_SIZE);
    removed = 1;
}

static void removeLocks(void)
{
    PIO_REMOVE_LOCK lock = &checkedLock.Lock;
    PVOID thread;
    CHECK((char *)&checkedLock.Debug == (char *)lock + WK_REMOVE_RETAIL_SIZE);
    CALL(LOCK_INIT, "IoInitializeRemoveLockEx")(lock, 0, 0, 0, WK_REMOVE_CHECKED_SIZE);
    CHECK(CALL(LOCK_ACQUIRE, "IoAcquireRemoveLockEx")(lock, NULL, "", 1, WK_REMOVE_CHECKED_SIZE)
        == STATUS_SUCCESS);
    CHECK(WkSchedCreateThread(remover, lock, &thread) == STATUS_SUCCESS);
    advance(50);
    CHECK(!removed && lock->Common.Removed && lock->Common.IoCount == 1);
    CHECK(removerRecord && (ULONG_PTR)checkedLock.Debug.Blocks == removerRecord);
    CHECK(CALL(LOCK_ACQUIRE, "IoAcquireRemoveLockEx")(lock, NULL, "", 1, WK_REMOVE_CHECKED_SIZE)
        == STATUS_DELETE_PENDING);
    CALL(LOCK_RELEASE, "IoReleaseRemoveLockEx")(lock, NULL, WK_REMOVE_CHECKED_SIZE);
    advance(20);
    CHECK(removed && !checkedLock.Debug.Blocks);
    WkObjectDereference(thread);
    CALL(LOCK_INIT, "IoInitializeRemoveLockEx")(lock, 0, 0, 0, WK_REMOVE_RETAIL_SIZE);
    CHECK(CALL(LOCK_ACQUIRE, "IoAcquireRemoveLockEx")(lock, lock, "", 1, WK_REMOVE_RETAIL_SIZE)
        == STATUS_SUCCESS);
    CALL(LOCK_RELEASE, "IoReleaseRemoveLockAndWaitEx")(lock, lock, WK_REMOVE_RETAIL_SIZE);
    CHECK(lock->Common.IoCount == 0);
}

/* --------------------------------------------------------- device queues */

static PIRP started[16];
static PDRIVER_CANCEL startedCancel[16];
static int starts, startNextInStart, depth, deepest;
static PIRP queueInStart;
static VOID startIo(PDEVICE_OBJECT device, PIRP irp)
{
    CHECK(WkIrql == DISPATCH_LEVEL && device->CurrentIrp == irp);
    if (++depth > deepest) deepest = depth;
    startedCancel[starts] = irp->CancelRoutine;
    started[starts++] = irp;
    if (queueInStart) {
        PIRP more = queueInStart;
        queueInStart = NULL;
        CALL(VOID (*)(PDEVICE_OBJECT, PIRP, PULONG, PDRIVER_CANCEL), "IoStartPacket")(device, more, NULL, NULL);
    }
    if (startNextInStart) CALL(VOID (*)(PDEVICE_OBJECT, BOOLEAN), "IoStartNextPacket")(device, TRUE);
    --depth;
}
static PIRP cancelledIrp;
static VOID cancelRoutine(PDEVICE_OBJECT device, PIRP irp)
{
    CHECK(WkIrql == DISPATCH_LEVEL);
    CHECK(CALL(BOOLEAN (*)(PKDEVICE_QUEUE, PKDEVICE_QUEUE_ENTRY), "KeRemoveEntryDeviceQueue")(&device->DeviceQueue, &irp->Tail.Overlay.DeviceQueueEntry));
    cancelledIrp = irp;
    CALL(VOID (*)(KIRQL), "IoReleaseCancelSpinLock")(irp->CancelIrql);
}

typedef VOID (*START)(PDEVICE_OBJECT, PIRP, PULONG, PDRIVER_CANCEL);
typedef BOOLEAN (*INSERT)(PKDEVICE_QUEUE, PKDEVICE_QUEUE_ENTRY);
typedef BOOLEAN (*INSERT_KEY)(PKDEVICE_QUEUE, PKDEVICE_QUEUE_ENTRY, ULONG);
typedef PKDEVICE_QUEUE_ENTRY (*REMOVE)(PKDEVICE_QUEUE);
typedef PKDEVICE_QUEUE_ENTRY (*REMOVE_KEY)(PKDEVICE_QUEUE, ULONG);

static void queueVersion(ULONG version, BOOLEAN windows95)
{
    KDEVICE_QUEUE q;
    KDEVICE_QUEUE_ENTRY e[2];
    vmmVersion = version;
    CALL(VOID (*)(PKDEVICE_QUEUE), "KeInitializeDeviceQueue")(&q);
    e[0].SortKey = 11;
    e[1].SortKey = 22;
    CHECK(!CALL(INSERT, "KeInsertDeviceQueue")(&q, &e[0]) && q.Busy && !e[0].Inserted);
    CHECK(CALL(INSERT, "KeInsertDeviceQueue")(&q, &e[1]) && e[1].Inserted);
    CHECK(e[0].SortKey == (windows95 ? 11 : 0) && e[1].SortKey == (windows95 ? 22 : 0));
    CHECK(CALL(BOOLEAN (*)(PKDEVICE_QUEUE, PKDEVICE_QUEUE_ENTRY), "KeRemoveEntryDeviceQueue")(&q, &e[1]));
    CHECK(maskIrql == (windows95 ? DISPATCH_LEVEL : PASSIVE_LEVEL) && WkIrql == PASSIVE_LEVEL);
}

static void queues(void)
{
    KDEVICE_QUEUE q;
    KDEVICE_QUEUE_ENTRY e[5];
    PDEVICE_OBJECT device = makeDevice(NULL);
    PIRP irps[5];
    ULONG key;
    int i;
    CALL(VOID (*)(PKDEVICE_QUEUE), "KeInitializeDeviceQueue")(&q);
    CHECK(!CALL(INSERT, "KeInsertDeviceQueue")(&q, &e[0]) && q.Busy && !e[0].Inserted);
    CHECK(CALL(INSERT_KEY, "KeInsertByKeyDeviceQueue")(&q, &e[1], 20) && CALL(INSERT_KEY, "KeInsertByKeyDeviceQueue")(&q, &e[2], 10) &&
          CALL(INSERT_KEY, "KeInsertByKeyDeviceQueue")(&q, &e[3], 20) && CALL(INSERT_KEY, "KeInsertByKeyDeviceQueue")(&q, &e[4], 30));
    CHECK(CALL(REMOVE_KEY, "KeRemoveByKeyDeviceQueue")(&q, 15) == &e[1] && CALL(REMOVE_KEY, "KeRemoveByKeyDeviceQueue")(&q, 99) == &e[2]);
    CHECK(e[3].Inserted && CALL(BOOLEAN (*)(PKDEVICE_QUEUE, PKDEVICE_QUEUE_ENTRY), "KeRemoveEntryDeviceQueue")(&q, &e[3]) &&
          !CALL(BOOLEAN (*)(PKDEVICE_QUEUE, PKDEVICE_QUEUE_ENTRY), "KeRemoveEntryDeviceQueue")(&q, &e[3]));
    CHECK(CALL(REMOVE, "KeRemoveDeviceQueue")(&q) == &e[4] && q.Busy && !CALL(REMOVE, "KeRemoveDeviceQueue")(&q) && !q.Busy);

    CHECK(!CALL(BOOLEAN (*)(VOID), "KeAreApcsDisabled")());
    /* KeRemoveByKeyDeviceQueueIfBusy: nothing from a queue that is not busy, the key's entry from one that is. */
    CHECK(!CALL(REMOVE_KEY, "KeRemoveByKeyDeviceQueueIfBusy")(&q, 0) && !q.Busy);
    CHECK(!CALL(INSERT, "KeInsertDeviceQueue")(&q, &e[0]) && q.Busy);
    CHECK(CALL(INSERT_KEY, "KeInsertByKeyDeviceQueue")(&q, &e[1], 20) && CALL(INSERT_KEY, "KeInsertByKeyDeviceQueue")(&q, &e[2], 10));
    CHECK(CALL(REMOVE_KEY, "KeRemoveByKeyDeviceQueueIfBusy")(&q, 15) == &e[1] && q.Busy);
    CHECK(CALL(REMOVE_KEY, "KeRemoveByKeyDeviceQueueIfBusy")(&q, 5) == &e[2] && q.Busy);
    CHECK(!CALL(REMOVE_KEY, "KeRemoveByKeyDeviceQueueIfBusy")(&q, 5) && !q.Busy);

    driver.DriverStartIo = startIo;
    for (i = 0; i < 5; ++i) irps[i] = WvIoAllocateIrp(1, FALSE);
    CALL(START, "IoStartPacket")(device, irps[0], NULL, NULL);
    CHECK(starts == 1 && started[0] == irps[0] && WkIrql == PASSIVE_LEVEL);
    key = 9;
    CALL(START, "IoStartPacket")(device, irps[1], &key, cancelRoutine);
    key = 5;
    CALL(START, "IoStartPacket")(device, irps[2], &key, NULL);
    CHECK(starts == 1 && irps[1]->CancelRoutine == cancelRoutine);
    irps[3]->Cancel = TRUE;            /* cancelled before it was queued */
    CALL(START, "IoStartPacket")(device, irps[3], NULL, cancelRoutine);
    CHECK(cancelledIrp == irps[3] && !irps[3]->CancelRoutine && WkIrql == PASSIVE_LEVEL);
    CHECK(CALL(BOOLEAN (*)(PIRP), "IoCancelIrp")(irps[1]) && cancelledIrp == irps[1] && WkIrql == PASSIVE_LEVEL);
    CALL(START, "IoStartPacket")(device, irps[4], NULL, NULL);
    CALL(VOID (*)(PDEVICE_OBJECT, BOOLEAN, ULONG), "IoStartNextPacketByKey")(device, FALSE, 3);
    CHECK(starts == 2 && started[1] == irps[2]);
    CALL(VOID (*)(PDEVICE_OBJECT, BOOLEAN), "IoStartNextPacket")(device, TRUE);
    CHECK(starts == 3 && started[2] == irps[4]);
    CALL(VOID (*)(PDEVICE_OBJECT, BOOLEAN), "IoStartNextPacket")(device, TRUE);
    CHECK(starts == 3 && !device->CurrentIrp && !device->DeviceQueue.Busy);
    startNextInStart = 1;
    CALL(START, "IoStartPacket")(device, irps[0], NULL, NULL);
    CHECK(starts == 4 && !device->CurrentIrp && !device->DeviceQueue.Busy && WkIrql == PASSIVE_LEVEL);
    for (i = 0; i < 5; ++i) WvIoFreeIrp(irps[i]);
    WvIoDeleteDevice(device);

    /* IoSetStartIoAttributes (WDM 1.20). Without it, a StartIo that starts
     * the next packet is entered again inside itself; deferred, it is not:
     * the next start waits until it returns, every packet still started in
     * order. Non-cancelable: the cancel routine is cleared before StartIo
     * where the start was cancelable, kept otherwise. */
    {
        typedef VOID (*ATTRIBUTES)(PDEVICE_OBJECT, BOOLEAN, BOOLEAN);
        int round;
        for (round = 0; round < 2; ++round) {
            device = makeDevice(NULL);
            if (round) CALL(ATTRIBUTES, "IoSetStartIoAttributes")(device, TRUE, FALSE);
            for (i = 0; i < 5; ++i) irps[i] = WvIoAllocateIrp(1, FALSE);
            starts = depth = deepest = 0;
            startNextInStart = 0;
            CALL(START, "IoStartPacket")(device, irps[0], NULL, NULL);
            for (i = 1; i < 4; ++i) CALL(START, "IoStartPacket")(device, irps[i], NULL, NULL);
            CHECK(starts == 1);
            startNextInStart = 1;
            CALL(VOID (*)(PDEVICE_OBJECT, BOOLEAN), "IoStartNextPacket")(device, TRUE);
            CHECK(starts == 4 && started[1] == irps[1] && started[2] == irps[2] && started[3] == irps[3]);
            CHECK(deepest == (round ? 1 : 3) && !device->CurrentIrp && !device->DeviceQueue.Busy);
            CHECK(WkIrql == PASSIVE_LEVEL && WkIoExtra(device)->StartIoCount == 0);
            /* Entered from IoStartPacket: a packet it queues and the next
             * start it asks wait until it returns, when deferred. */
            starts = depth = deepest = 0;
            queueInStart = irps[4];
            CALL(START, "IoStartPacket")(device, irps[0], NULL, NULL);
            CHECK(starts == 2 && started[0] == irps[0] && started[1] == irps[4]);
            CHECK(deepest == (round ? 1 : 2) && !device->CurrentIrp && !device->DeviceQueue.Busy);
            CHECK(WkIoExtra(device)->StartIoCount == 0 && WkIrql == PASSIVE_LEVEL);
            startNextInStart = 0;
            for (i = 0; i < 5; ++i) WvIoFreeIrp(irps[i]);
            WvIoDeleteDevice(device);
        }
        device = makeDevice(NULL);
        CALL(ATTRIBUTES, "IoSetStartIoAttributes")(device, FALSE, TRUE);
        CALL(ATTRIBUTES, "IoSetStartIoAttributes")(device, FALSE, FALSE);    /* never cleared */
        for (i = 0; i < 5; ++i) irps[i] = WvIoAllocateIrp(1, FALSE);
        starts = 0;
        CALL(START, "IoStartPacket")(device, irps[0], NULL, cancelRoutine);
        CHECK(starts == 1 && !startedCancel[0] && !irps[0]->CancelRoutine);
        CALL(START, "IoStartPacket")(device, irps[1], NULL, cancelRoutine);
        CALL(START, "IoStartPacket")(device, irps[2], NULL, cancelRoutine);
        CHECK(starts == 1 && irps[1]->CancelRoutine == cancelRoutine);    /* queued: still cancelable */
        CALL(VOID (*)(PDEVICE_OBJECT, BOOLEAN), "IoStartNextPacket")(device, TRUE);
        CHECK(starts == 2 && started[1] == irps[1] && !startedCancel[1]);
        CALL(VOID (*)(PDEVICE_OBJECT, BOOLEAN), "IoStartNextPacket")(device, FALSE);
        CHECK(starts == 3 && started[2] == irps[2] && startedCancel[2] == cancelRoutine);
        irps[2]->CancelRoutine = NULL;
        CALL(VOID (*)(PDEVICE_OBJECT, BOOLEAN), "IoStartNextPacket")(device, TRUE);
        CHECK(starts == 3 && !device->CurrentIrp);
        for (i = 0; i < 5; ++i) WvIoFreeIrp(irps[i]);
        WvIoDeleteDevice(device);
    }
}

/* ------------------------------------------------------------ I/O timers */

static int ticks[3];
static PDEVICE_OBJECT timed[3];
static int deleteOnTick = -1, stopOnTick = -1, startOther = -1;
static VOID onTimer(PDEVICE_OBJECT device, PVOID context)
{
    int k = (int)(ULONG_PTR)context;
    CHECK(WkIrql == DISPATCH_LEVEL && device == timed[k]);
    ++ticks[k];
    if (startOther >= 0) CALL(VOID (*)(PDEVICE_OBJECT), "IoStartTimer")(timed[startOther]);
    if (stopOnTick == k) CALL(VOID (*)(PDEVICE_OBJECT), "IoStopTimer")(device);
    if (deleteOnTick >= 0) { WvIoDeleteDevice(timed[deleteOnTick]); deleteOnTick = -1; }
}
typedef NTSTATUS (*INIT_TIMER)(PDEVICE_OBJECT, VOID (*)(PDEVICE_OBJECT, PVOID), PVOID);

static void timers(void)
{
    int i;
    long before;
    for (i = 0; i < 3; ++i) timed[i] = makeDevice(NULL);
    CHECK(CALL(INIT_TIMER, "IoInitializeTimer")((PDEVICE_OBJECT)&driver, onTimer, NULL) == STATUS_INVALID_PARAMETER);
    allocationsLeft = 0;
    CHECK(CALL(INIT_TIMER, "IoInitializeTimer")(timed[0], onTimer, NULL) == STATUS_INSUFFICIENT_RESOURCES);
    allocationsLeft = -1;
    before = blocksOut;
    for (i = 0; i < 3; ++i) CHECK(CALL(INIT_TIMER, "IoInitializeTimer")(timed[i], onTimer, (PVOID)(ULONG_PTR)i) == STATUS_SUCCESS);
    CHECK(CALL(INIT_TIMER, "IoInitializeTimer")(timed[0], onTimer, (PVOID)0) == STATUS_SUCCESS && blocksOut == before + 3);
    advance(2500);
    CHECK(!ticks[0]);
    CALL(VOID (*)(PDEVICE_OBJECT), "IoStartTimer")(timed[0]);
    CALL(VOID (*)(PDEVICE_OBJECT), "IoStartTimer")(timed[1]);
    advance(3100);
    CHECK(ticks[0] == 3 && ticks[1] == 3 && !ticks[2]);
    startOther = 2;
    advance(1000);
    startOther = -1;
    advance(1000);
    CHECK(ticks[2] >= 1 && ticks[2] <= 2);
    ticks[0] = ticks[1] = ticks[2] = 0;
    deleteOnTick = 1;                  /* one routine deletes the other's device */
    advance(1000);
    CHECK(!ticks[1] && blocksOut == before + 1);
    advance(2000);
    CHECK(!ticks[1] && ticks[0] == 3 && ticks[2] == 3 && blocksOut == before + 1);
    stopOnTick = 0;
    CALL(VOID (*)(PDEVICE_OBJECT), "IoStopTimer")(timed[2]);
    ticks[0] = ticks[2] = 0;
    advance(5000);
    CHECK(ticks[0] == 1 && !ticks[2]);
    /* After a full stop a start runs it again. */
    CALL(VOID (*)(PDEVICE_OBJECT), "IoStartTimer")(timed[2]);
    advance(1100);
    CHECK(ticks[2] == 1);
    CALL(VOID (*)(PDEVICE_OBJECT), "IoStopTimer")((PDEVICE_OBJECT)&driver);
    WvIoDeleteDevice(timed[0]);
    CHECK(blocksOut == before - 1);

    /* Keep the device alive so the timer entry and reference can be checked separately. */
    WkObjectReference(timed[2]);
    WvIoDeleteDevice(timed[2]);
    CHECK(blocksOut == before - 2 && WkIoExtra(timed[2])->Deleted);
    CHECK(CALL(INIT_TIMER, "IoInitializeTimer")(timed[2], onTimer, NULL) == STATUS_INVALID_PARAMETER);
    WkObjectDereference(timed[2]);
    CHECK(blocksOut == before - 3);
    clockMs += 1100;
    WkSchedTick();
    CHECK(WkSchedPass() && ticks[2] == 1 && blocksOut == before - 3);
}

/* -------------------------------------------------------- idle detection */

/* The whole of it on this backend: the thread, the clock, the hooks and the
 * request through the real PoRequestPowerIrp (design record 0185). */
static int idleIrps;
static PDEVICE_OBJECT idleDevice;
static NTSTATUS idlePower(PDEVICE_OBJECT device, PIRP irp)
{
    PIO_STACK_LOCATION s = IoGetCurrentIrpStackLocation(irp);
    CHECK(device == idleDevice && s->MajorFunction == IRP_MJ_POWER && s->MinorFunction == IRP_MN_SET_POWER);
    CHECK(s->Parameters.Power.Type == DevicePowerState && s->Parameters.Power.State.DeviceState == PowerDeviceD3);
    ++idleIrps;
    CALL(POWER_STATE (*)(PDEVICE_OBJECT, POWER_STATE_TYPE, POWER_STATE), "PoSetPowerState")
        (device, DevicePowerState, s->Parameters.Power.State);
    irp->IoStatus.Status = STATUS_SUCCESS;
    WvIofCompleteRequest(irp, IO_NO_INCREMENT);
    return STATUS_SUCCESS;
}

static void idleDetection(void)
{
    typedef PULONG (*REGISTER)(PDEVICE_OBJECT, ULONG, ULONG, DEVICE_POWER_STATE);
    REGISTER enroll = CALL(REGISTER, "PoRegisterDeviceForIdleDetection");
    PVOID dispatch = (PVOID)driver.MajorFunction[IRP_MJ_POWER];
    POWER_STATE d0;
    PULONG cell;
    long before;
    d0.DeviceState = PowerDeviceD0;
    driver.MajorFunction[IRP_MJ_POWER] = idlePower;
    idleDevice = makeDevice(NULL);
    CHECK(!enroll(idleDevice, 1, 1, PowerDeviceD3));      /* not started */
    WkSvcIdleStart();
    advance(3000);
    before = blocksOut;
    cell = enroll(idleDevice, 1, 3, PowerDeviceD3);
    CHECK(cell && blocksOut == before + 1);
    advance(3500);
    CHECK(!idleIrps && *cell == 2);
    advance(1000);
    CHECK(idleIrps == 1 && *cell == 3 && blocksOut == before + 1);
    advance(10000);
    CHECK(idleIrps == 1 && *cell == 3);
    /* Used again, and busied each second through the exported routine. */
    CALL(POWER_STATE (*)(PDEVICE_OBJECT, POWER_STATE_TYPE, POWER_STATE), "PoSetPowerState")(idleDevice, DevicePowerState, d0);
    {
        int i;
        for (i = 0; i < 10; ++i) {
            CALL(VOID (*)(PULONG), "PoSetDeviceBusy")(cell);
            advance(1000);
        }
    }
    CHECK(idleIrps == 1);
    advance(5000);
    CHECK(idleIrps == 2);
    CALL(POWER_STATE (*)(PDEVICE_OBJECT, POWER_STATE_TYPE, POWER_STATE), "PoSetPowerState")(idleDevice, DevicePowerState, d0);
    CALL(VOID (*)(PULONG), "PoSetDeviceBusy")(cell);
    CHECK(!enroll(idleDevice, 0, 0, PowerDeviceD3));
    advance(10000);
    CHECK(idleIrps == 2);
    /* Deleted with a reference still out: forgotten at once, and refused. */
    CHECK(enroll(idleDevice, 1, 1, PowerDeviceD3) == cell);
    WkObjectReference(idleDevice);
    WvIoDeleteDevice(idleDevice);
    CHECK(blocksOut == before && !enroll(idleDevice, 1, 1, PowerDeviceD3));
    CHECK(!enroll((PDEVICE_OBJECT)&driver, 1, 1, PowerDeviceD3));
    advance(5000);
    CHECK(idleIrps == 2 && blocksOut == before);
    WkObjectDereference(idleDevice);
    WkPoIdleClose();
    WkSchedPass();
    driver.MajorFunction[IRP_MJ_POWER] = (PDRIVER_DISPATCH)dispatch;
}

/* ---------------------------------------------------------- share access */

typedef NTSTATUS (*CHECK_SHARE)(ACCESS_MASK, ULONG, PFILE_OBJECT, PSHARE_ACCESS, BOOLEAN);
static void sharing(void)
{
    FILE_OBJECT a, b;
    SHARE_ACCESS s;
    CHECK_SHARE check = CALL(CHECK_SHARE, "IoCheckShareAccess");
    memset(&s, 0xff, sizeof(s));
    CALL(VOID (*)(ACCESS_MASK, ULONG, PFILE_OBJECT, PSHARE_ACCESS), "IoSetShareAccess")(FILE_READ_DATA, FILE_SHARE_READ, &a, &s);
    CHECK(s.OpenCount == 1 && s.Readers == 1 && !s.Writers && s.SharedRead == 1 && !s.SharedWrite && a.ReadAccess && a.SharedRead);
    CHECK(check(FILE_READ_DATA, FILE_SHARE_READ, &b, &s, TRUE) == STATUS_SUCCESS && s.OpenCount == 2 && s.Readers == 2);
    CHECK(check(FILE_WRITE_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, &b, &s, TRUE) == STATUS_SHARING_VIOLATION && s.OpenCount == 2);
    CHECK(check(FILE_READ_DATA, 0, &b, &s, TRUE) == STATUS_SHARING_VIOLATION);
    CHECK(check(DELETE, FILE_SHARE_READ, &b, &s, FALSE) == STATUS_SHARING_VIOLATION);
    CHECK(check(0, 0, &b, &s, TRUE) == STATUS_SUCCESS && s.OpenCount == 2 && !b.SharedRead);
    CHECK(check(FILE_EXECUTE, FILE_SHARE_READ, &b, &s, FALSE) == STATUS_SUCCESS && s.OpenCount == 2 && b.ReadAccess);
    CALL(VOID (*)(ACCESS_MASK, ULONG, PFILE_OBJECT, PSHARE_ACCESS), "IoSetShareAccess")(FILE_APPEND_DATA | DELETE, FILE_SHARE_WRITE | FILE_SHARE_DELETE, &a, &s);
    CHECK(check(FILE_APPEND_DATA, FILE_SHARE_WRITE, &b, &s, TRUE) == STATUS_SHARING_VIOLATION);
    CHECK(check(FILE_APPEND_DATA, FILE_SHARE_WRITE | FILE_SHARE_DELETE, &b, &s, TRUE) == STATUS_SUCCESS && s.Writers == 2 && s.Deleters == 1 &&
          s.SharedDelete == 2);
}

/* -------------------------------------------------------- lookaside lists */

static int ownAllocations, ownFrees;
static PVOID NTAPI ownAllocate(POOL_TYPE type, SIZE_T bytes, ULONG tag)
{ CHECK(type == PagedPool && bytes == 100 && tag == 7); ++ownAllocations; return WkPoolAllocate(bytes); }
static VOID NTAPI ownFree(PVOID p) { ++ownFrees; WkPoolFree(p); }
typedef VOID (*INIT_PAGED)(PPAGED_LOOKASIDE_LIST, PVOID, PVOID, ULONG, SIZE_T, ULONG, USHORT);
typedef VOID (*INIT_NPAGED)(PNPAGED_LOOKASIDE_LIST, PVOID, PVOID, ULONG, SIZE_T, ULONG, USHORT);
typedef PVOID (*TAKE)(PPAGED_LOOKASIDE_LIST);
typedef VOID (*GIVE)(PPAGED_LOOKASIDE_LIST, PVOID);

static PVOID NTAPI allocateEx(POOL_TYPE type, SIZE_T bytes, ULONG tag, PVOID list)
{
    CHECK(list != NULL);
    return ownAllocate(type, bytes, tag);
}

static VOID NTAPI freeEx(PVOID block, PVOID list)
{
    PGENERAL_LOOKASIDE lookaside = list;
    CHECK(lookaside->Tag == 7 && lookaside->ListHead.Depth == 0);
    ownFree(block);
}

static void lookasides(void)
{
    PAGED_LOOKASIDE_LIST p;
    NPAGED_LOOKASIDE_LIST n;
    PVOID blocks[6], again;
    long before = blocksOut;
    int i;
    vmmVersion = 0x0403;
    CALL(INIT_PAGED, "ExInitializePagedLookasideList")(&p, (PVOID)ownAllocate, (PVOID)ownFree, 0, 100, 7, 0);
    for (i = 0; i < 6; ++i) blocks[i] = CALL(TAKE, "ExAllocateFromPagedLookasideList")(&p);
    CHECK(ownAllocations == 6);
    for (i = 0; i < 6; ++i) CALL(GIVE, "ExFreeToPagedLookasideList")(&p, blocks[i]);
    CHECK(ownFrees == 2 && p.L.ListHead.Depth == 4 && p.L.FreeMisses == 2);
    again = CALL(TAKE, "ExAllocateFromPagedLookasideList")(&p);
    CHECK(again == blocks[3] && ownAllocations == 6 && p.L.TotalAllocates == 7 && p.L.AllocateMisses == 6);
    CALL(GIVE, "ExFreeToPagedLookasideList")(&p, again);
    CALL(VOID (*)(PPAGED_LOOKASIDE_LIST), "ExDeletePagedLookasideList")(&p);
    CHECK(ownFrees == 6 && blocksOut == before);
    CHECK(p.L.TotalAllocates == 12 && p.L.AllocateMisses == 7 &&
          p.L.TotalFrees == 7 && p.L.FreeMisses == 2 && !p.L.ListEntry.Flink);
    CHECK(p.L.ListHead.Sequence == 10);
    /* Use the Windows 2000 DDK field and callback contract on a miss. */
    memset(&n, 0xff, sizeof(n));
    CALL(INIT_NPAGED, "ExInitializeNPagedLookasideList")(&n, NULL, NULL, 0, 1, 7, 0);
    CHECK(n.L.Depth == 4 && n.L.MaximumDepth == 256 && n.L.Size == 1 &&
          n.L.Type == NonPagedPool && n.L.Tag == 7 && !n.L.ListHead.Next &&
          n.Lock__ObsoleteButDoNotDelete == (KSPIN_LOCK)-1 && n.L.ListEntry.Flink);
    again = ((PVOID (*)(POOL_TYPE, SIZE_T, ULONG))n.L.Allocate)(n.L.Type, n.L.Size, n.L.Tag);
    CHECK(again && poolType == NonPagedPool && poolTag == 7 && poolSize == 1);
    ((VOID (*)(PVOID))n.L.Free)(again);
    n.L.TotalAllocates = n.L.AllocateMisses = 4294968;
    WkWdmAdjustLookasides(clockMs + 999);
    CHECK(n.L.Depth == 4 && n.L.LastTotalAllocates == 0);
    WkWdmAdjustLookasides(clockMs + 1000);
    CHECK(n.L.Depth == 34 && n.L.LastTotalAllocates == 4294968 && n.L.LastAllocateMisses == 4294968);
    WkWdmAdjustLookasides(clockMs + 2000);
    CHECK(n.L.Depth == 34);
    WkWdmAdjustLookasides(clockMs + 3000);
    WkWdmAdjustLookasides(clockMs + 4000);
    CHECK(n.L.Depth == 24);
    CALL(VOID (*)(PNPAGED_LOOKASIDE_LIST), "ExDeleteNPagedLookasideList")(&n);
    CHECK(n.L.TotalAllocates == 4294969 && n.L.AllocateMisses == 4294969 && !n.L.ListEntry.Flink);
    WkWdmAdjustLookasides(clockMs + 5000);
    WkWdmAdjustLookasides(clockMs + 6000);
    WkWdmAdjustLookasides(clockMs + 7000);
    CHECK(n.L.Depth == 24 && blocksOut == before);
    memset(&p, 0xff, sizeof(p));
    CALL(INIT_PAGED, "ExInitializePagedLookasideList")(&p, NULL, NULL, 0, 100, 0xAB, 99);
    CHECK(p.L.Depth == 4 && p.L.MaximumDepth == 99 && p.Lock.Count == -1);
    again = CALL(TAKE, "ExAllocateFromPagedLookasideList")(&p);
    CHECK(again && poolType == PagedPool && poolTag == 0xAB && poolSize == 100);
    CALL(GIVE, "ExFreeToPagedLookasideList")(&p, again);
    CALL(VOID (*)(PPAGED_LOOKASIDE_LIST), "ExDeletePagedLookasideList")(&p);
    CHECK(blocksOut == before);

    Wk600InitLookaside(&p.L, PagedPool, (PVOID)allocateEx, (PVOID)freeEx, 100, 7, 2);
    CHECK(p.L.Type == PagedPool && p.L.Size == 100 && p.L.MaximumDepth == 2 && !p.L.ListHead.Depth);
    again = ((PVOID (NTAPI *)(POOL_TYPE, SIZE_T, ULONG, PVOID))p.L.Allocate)
        (p.L.Type, p.L.Size, p.L.Tag, &p.L);
    CALL(GIVE, "ExFreeToPagedLookasideList")(&p, again);
    CHECK(p.L.ListHead.Depth == 1);
    Wk600EmptyLookaside(&p.L);
    Wk600InitLookaside(&p.L, 4 | WK_600_POOL_RAISE, NULL, NULL, 100, 7, 256);
    allocationsLeft = 0;
    {
        PVOID (NTAPI *allocateExDefault)(POOL_TYPE, SIZE_T, ULONG, PVOID) =
            (PVOID (NTAPI *)(POOL_TYPE, SIZE_T, ULONG, PVOID))p.L.Allocate;
        CHECK(!allocateExDefault(p.L.Type, p.L.Size, p.L.Tag, &p.L));
        CHECK(raisedStatus == STATUS_INSUFFICIENT_RESOURCES);
    }
    allocationsLeft = -1;
    CHECK(ownAllocations == 7 && ownFrees == 7 && blocksOut == before);
    hidePoolServices = TRUE;
    CALL(INIT_NPAGED, "ExInitializeNPagedLookasideList")(&n, NULL, NULL, 0, 100, 7, 2);
    CALL(INIT_PAGED, "ExInitializePagedLookasideList")(&p, NULL, NULL, 0, 100, 7, 2);
    CHECK(n.L.Depth == 2 && n.L.MaximumDepth == 2 && n.L.Allocate && n.L.Free);
    CHECK(p.L.Depth == 2 && p.L.MaximumDepth == 2 && p.L.Allocate && p.L.Free);
    if (n.L.Allocate && n.L.Free) {
        again = ((PVOID (*)(POOL_TYPE, SIZE_T, ULONG))n.L.Allocate)(n.L.Type, n.L.Size, n.L.Tag);
        CHECK(again != NULL);
        ((VOID (*)(PVOID))n.L.Free)(again);
    }
    if (p.L.Allocate && p.L.Free) {
        again = CALL(TAKE, "ExAllocateFromPagedLookasideList")(&p);
        CHECK(again != NULL);
        if (again) CALL(GIVE, "ExFreeToPagedLookasideList")(&p, again);
    }
    WkWdmAdjustLookasides(clockMs + 8000);
    WkWdmAdjustLookasides(clockMs + 9000);
    WkWdmAdjustLookasides(clockMs + 10000);
    WkWdmAdjustLookasides(clockMs + 11000);
    CHECK(n.L.Depth == 2 && p.L.Depth == 2);
    CALL(VOID (*)(PNPAGED_LOOKASIDE_LIST), "ExDeleteNPagedLookasideList")(&n);
    CALL(VOID (*)(PPAGED_LOOKASIDE_LIST), "ExDeletePagedLookasideList")(&p);
    CHECK(blocksOut == before);
    hidePoolServices = FALSE;
    vmmVersion = 0x0400;
}

/* ------------------------------------------------------------ the others */

typedef PKEVENT (*CREATE_EVENT)(PUNICODE_STRING, PHANDLE);
typedef NTSTATUS (*CLOSE)(HANDLE);
typedef NTSTATUS (*BY_HANDLE)(HANDLE, ACCESS_MASK, PVOID, KPROCESSOR_MODE, PVOID *, PVOID);

static void events(void)
{
    HANDLE a = NULL, b = NULL, c = NULL;
    PKEVENT e, f, g;
    PVOID body = NULL;
    long before = blocksOut;
    int made, limit;
    HANDLE handles[600];
    e = CALL(CREATE_EVENT, "IoCreateNotificationEvent")(uni("\\BaseNamedObjects\\One"), &a);
    f = CALL(CREATE_EVENT, "IoCreateNotificationEvent")(uni("\\basenamedobjects\\ONE"), &b);
    g = CALL(CREATE_EVENT, "IoCreateNotificationEvent")(uni("\\BaseNamedObjects\\Two"), &c);
    CHECK(e && e == f && g && g != e && a != b && e->Header.SignalState == 1);
    CALL(VOID (*)(PKEVENT), "KeClearEvent")(e);
    CHECK(CALL(CLOSE, "ZwClose")(a) == STATUS_SUCCESS && !f->Header.SignalState);
    CHECK(CALL(BY_HANDLE, "ObReferenceObjectByHandle")(b, 0, *(PVOID *)find("IoFileObjectType"),
        KernelMode, &body, NULL) == STATUS_OBJECT_TYPE_MISMATCH && !body);
    if (body) WkObjectDereference(body);
    body = NULL;
    CHECK(CALL(BY_HANDLE, "ObReferenceObjectByHandle")(b, 0, *(PVOID *)find("IoFileObjectType"),
        UserMode, &body, NULL) == STATUS_INVALID_HANDLE && !body);   /* record 0029, section 3.14 */
    if (body) WkObjectDereference(body);
    body = NULL;
    CHECK(CALL(BY_HANDLE, "ObReferenceObjectByHandle")(b, 0, *(PVOID *)find("ExEventObjectType"),
        KernelMode, &body, NULL) == STATUS_SUCCESS && body == f);
    CHECK(CALL(CLOSE, "ZwClose")(b) == STATUS_SUCCESS && blocksOut > before);
    CHECK(CALL(CREATE_EVENT, "IoCreateNotificationEvent")(uni("\\BaseNamedObjects\\One"), &a) == f);
    CALL(CLOSE, "ZwClose")(a);
    WkObjectDereference(body);
    e = CALL(CREATE_EVENT, "IoCreateNotificationEvent")(uni("\\BaseNamedObjects\\One"), &a);
    CHECK(e && e->Header.SignalState == 1);      /* a new one: the first had gone */
    CALL(CLOSE, "ZwClose")(a);
    CALL(CLOSE, "ZwClose")(c);
    CHECK(blocksOut == before);
    /* A synchronization event of its own name, and the one name for both kinds. */
    e = CALL(CREATE_EVENT, "IoCreateSynchronizationEvent")(uni("\\BaseNamedObjects\\Sync"), &a);
    CHECK(e && e->Header.Type == SynchronizationEvent && e->Header.SignalState == 1);
    f = CALL(CREATE_EVENT, "IoCreateNotificationEvent")(uni("\\BaseNamedObjects\\sync"), &b);
    CHECK(f == e);
    CALL(CLOSE, "ZwClose")(a);
    CALL(CLOSE, "ZwClose")(b);
    CHECK(blocksOut == before);
    CHECK(!CALL(CREATE_EVENT, "IoCreateNotificationEvent")(NULL, &a) && !CALL(CREATE_EVENT, "IoCreateNotificationEvent")(uni("x"), NULL));
    allocationsLeft = 0;
    CHECK(!CALL(CREATE_EVENT, "IoCreateNotificationEvent")(uni("x"), &a));
    allocationsLeft = -1;
    for (made = 0; made < 600 && CALL(CREATE_EVENT, "IoCreateNotificationEvent")(uni("x"), &handles[made]); ++made) ;
    limit = made;
    CHECK(limit > 100 && limit < 600); /* the handle table's limit, refused whole */
    while (made) CALL(CLOSE, "ZwClose")(handles[--made]);
    CHECK(blocksOut == before);
}

typedef NTSTATUS (*SUGGEST)(PDEVICE_OBJECT, PUNICODE_STRING, BOOLEAN, PUNICODE_STRING);
typedef NTSTATUS (*INSTANCE_IDS)(GUID *, ULONG, ULONG *);

static void management(void)
{
    GUID one = { 1, 2, 3, { 4 } }, two = { 1, 2, 3, { 5 } };
    ULONG id = 99;
    UNICODE_STRING s;
    PDEVICE_OBJECT pdo = makeDevice(NULL);
    long before;
    INSTANCE_IDS ids = CALL(INSTANCE_IDS, "IoWMIAllocateInstanceIds");
    SUGGEST suggest = CALL(SUGGEST, "IoWMISuggestInstanceName");
    CHECK(ids(&one, 3, &id) == STATUS_SUCCESS && id == 0 && ids(&two, 1, &id) == STATUS_SUCCESS && id == 0 &&
          ids(&one, 1, &id) == STATUS_SUCCESS && id == 3);
    CHECK(ids(&one, 0xffffffff, &id) == STATUS_INSUFFICIENT_RESOURCES && ids(&one, 1, &id) == STATUS_SUCCESS && id == 4);
    CHECK(ids(NULL, 1, &id) == STATUS_INVALID_PARAMETER && ids(&one, 0, &id) == STATUS_INVALID_PARAMETER);
    allocationsLeft = 0;
    two.Data1 = 77;
    CHECK(ids(&two, 1, &id) == STATUS_INSUFFICIENT_RESOURCES && ids(&one, 1, &id) == STATUS_SUCCESS && id == 5);
    allocationsLeft = -1;
    before = blocksOut;
    CHECK(suggest(pdo, NULL, FALSE, &s) == STATUS_SUCCESS && wideIs(&s, "Dev"));
    WkPoolFree(s.Buffer);
    CHECK(suggest(pdo, uni("\\??\\link"), FALSE, &s) == STATUS_SUCCESS && wideIs(&s, "Dev"));
    WkPoolFree(s.Buffer);
    CHECK(suggest(pdo, uni("link"), TRUE, &s) == STATUS_SUCCESS && wideIs(&s, "Dev_link"));
    WkPoolFree(s.Buffer);
    CHECK(suggest(NULL, uni("link"), FALSE, &s) == STATUS_SUCCESS && wideIs(&s, "link"));
    WkPoolFree(s.Buffer);
    CHECK(suggest(NULL, NULL, TRUE, &s) == STATUS_INVALID_PARAMETER && suggest(pdo, NULL, FALSE, NULL) == STATUS_INVALID_PARAMETER);
    allocationsLeft = 1;
    CHECK(suggest(pdo, NULL, FALSE, &s) == STATUS_INSUFFICIENT_RESOURCES);
    allocationsLeft = -1;
    descriptionStatus = STATUS_INVALID_DEVICE_REQUEST;
    CHECK(suggest(pdo, NULL, FALSE, &s) == STATUS_INVALID_DEVICE_REQUEST);
    descriptionStatus = STATUS_SUCCESS;
    CHECK(blocksOut == before);
    CHECK(CALL(NTSTATUS (*)(PVOID), "IoWMIWriteEvent")(&s) == STATUS_UNSUCCESSFUL);
    WvIoDeleteDevice(pdo);
}

static void others(void)
{
    UCHAR bytes[3] = { 0 };
    USHORT words[2] = { 0 };
    ULONG longs[2] = { 5, 6 };
    LARGE_INTEGER frequency;
    LONGLONG first;
    MDL mdl;
    PDEVICE_OBJECT low = makeDevice("\\Device\\Low"), high = makeDevice(NULL), attached = NULL;
    IO_ERROR_LOG_PACKET *entry;
    long before = blocksOut;
    PVOID p;
    CALL(VOID (*)(PUCHAR, PUCHAR, ULONG), "READ_PORT_BUFFER_UCHAR")((PUCHAR)0x3f8, bytes, 2);
    CHECK(bytes[0] == 0x11 && bytes[1] == 0x11 && !bytes[2]);
    CALL(VOID (*)(PUSHORT, PUSHORT, ULONG), "READ_PORT_BUFFER_USHORT")((PUSHORT)0x3f8, words, 1);
    CHECK(words[0] == 0x2211 && !words[1]);
    CALL(VOID (*)(PULONG, PULONG, ULONG), "WRITE_PORT_BUFFER_ULONG")((PULONG)0x3f8, longs, 2);
    CHECK(portWrites == 2 && portLast == 6);
    CALL(VOID (*)(PULONG, PULONG, ULONG), "READ_PORT_BUFFER_ULONG")((PULONG)0x3f8, longs, 0);
    CHECK(longs[0] == 5);
    {
        LONGLONG (*query)(PLARGE_INTEGER) = CALL(LONGLONG (*)(PLARGE_INTEGER), "KeQueryPerformanceCounter");
        pitTicks = 0x1ffffffffULL;
        first = query(&frequency);
        CHECK(frequency.QuadPart == 1193182 && first == (LONGLONG)pitTicks);
        ++pitTicks;
        CHECK(query(NULL) == first + 1);
        --pitTicks;
        CHECK(query(NULL) == first + 1);
    }
    CALL(VOID (*)(VOID), "KeEnterCriticalRegion")();
    CHECK(CALL(BOOLEAN (*)(VOID), "KeAreApcsDisabled")());
    CALL(VOID (*)(VOID), "KeLeaveCriticalRegion")();
    CHECK(!CALL(BOOLEAN (*)(VOID), "KeAreApcsDisabled")());
    CALL(VOID (*)(VOID), "KeFlushWriteBuffer")();
    CHECK(CALL(KPROCESSOR_MODE (*)(VOID), "ExGetPreviousMode")() == KernelMode);
    CHECK(CALL(ULONG (*)(ULONG, BOOLEAN), "ExSetTimerResolution")(1000, TRUE) == 100000);
    CHECK(CALL(NTSTATUS (*)(PVOID), "KeSaveFloatingPointState")(longs) == (NTSTATUS)0xc000014a);
    CHECK(CALL(PVOID (*)(PVOID), "MmLockPagableDataSection")(longs) == longs && CALL(PVOID (*)(PVOID), "MmPageEntireDriver")(longs) == longs);
    CALL(VOID (*)(PVOID), "MmLockPagableSectionByHandle")(longs);
    CHECK(!*(BOOLEAN *)find("Mm64BitPhysicalAddress") && *(BOOLEAN *)find("KdDebuggerNotPresent") && !*(BOOLEAN *)find("NlsMbCodePageTag"));
    WkVxd95MultiByte = TRUE;
    CHECK(*(BOOLEAN *)find("NlsMbCodePageTag"));
    WkVxd95MultiByte = FALSE;
    CHECK((p = CALL(PVOID (*)(PVOID, ULONG), "PoRegisterSystemState")(NULL, 1)) != NULL && CALL(PVOID (*)(PVOID, ULONG), "PoRegisterSystemState")(p, 2) == p);
    CALL(VOID (*)(PVOID), "PoUnregisterSystemState")(p);
    CALL(VOID (*)(ULONG), "PoSetSystemState")(1);
    CHECK(CALL(NTSTATUS (*)(ULONG, PVOID, ULONG, PVOID, ULONG), "ZwPowerInformation")(0, NULL, 0, NULL, 0) == STATUS_NOT_IMPLEMENTED);
    {
        ULONG (*querySize)(VOID) = CALL(ULONG (*)(VOID), "MmQuerySystemSize");
        physicalPages = 0x1300;
        CHECK(querySize() == 0);
        ++physicalPages;
        CHECK(querySize() == 1);
        physicalPages = 0x1fff;
        CHECK(querySize() == 1);
        ++physicalPages;
        CHECK(querySize() == 2);
    }
    p = CALL(PVOID (*)(POOL_TYPE, SIZE_T), "ExAllocatePoolWithQuota")(PagedPool, 8);
    CHECK(p && blocksOut == before + 1);
    WkPoolFree(p);

    CHECK(CALL(PMDL (*)(PMDL, PVOID, SIZE_T), "MmCreateMdl")(NULL, longs, 8) && mdlsMade == 1);
    memset(&mdl, 0xff, sizeof(mdl));
    CHECK(CALL(PMDL (*)(PMDL, PVOID, SIZE_T), "MmCreateMdl")(&mdl, (PVOID)0x12ffe, 4) == &mdl && mdl.StartVa == (PVOID)0x12000 && mdl.ByteOffset == 0xffe &&
          mdl.ByteCount == 4 && !mdl.Next && !mdl.MdlFlags && mdl.Size == (CSHORT)(sizeof(MDL) + 8));
    CHECK(!CALL(PMDL (*)(PMDL, PVOID, SIZE_T), "MmCreateMdl")(NULL, (PVOID)0x12ffe, 0xffffffffUL));
    CHECK(mdlsMade == 1);
    CHECK(!CALL(PMDL (*)(PMDL, PVOID, SIZE_T), "MmCreateMdl")(&mdl, (PVOID)0x12ffe, 0xffffffffUL));
    CHECK(mdl.ByteCount == 4 && mdl.Size == (CSHORT)(sizeof(MDL) + 8));
    vmmVersion = 0x030a;
    CHECK(!CALL(PMDL (*)(PMDL, PVOID, SIZE_T), "MmCreateMdl")(&mdl, (PVOID)0x12ffe, 0xffffffffUL));
    CHECK(mdl.ByteCount == 4 && mdl.Size == (CSHORT)(sizeof(MDL) + 8));
    vmmVersion = 0x0400;

    {
        PVOID (*lookup)(PUNICODE_STRING) = CALL(PVOID (*)(PUNICODE_STRING), "MmGetSystemRoutineAddress");
        UNICODE_STRING *bad = uni("KeSetEventXYZ");
        bad->Buffer[10] = 0;
        CHECK(!lookup(bad));
        bad = uni("KeSetEvent");
        ++bad->Length;
        CHECK(!lookup(bad));
        bad = uni("KeSetEvent");
        bad->MaximumLength = 0;
        CHECK(!lookup(bad));
    }
    CHECK(CALL(PVOID (*)(PUNICODE_STRING), "MmGetSystemRoutineAddress")(uni("KeSetEvent")) == find("KeSetEvent") &&
          CALL(PVOID (*)(PUNICODE_STRING), "MmGetSystemRoutineAddress")(uni("HalOnly")) == (PVOID)&portValue &&
          !CALL(PVOID (*)(PUNICODE_STRING), "MmGetSystemRoutineAddress")(uni("NoSuchRoutine")) &&
          !CALL(PVOID (*)(PUNICODE_STRING), "MmGetSystemRoutineAddress")(NULL));
    {
        /* Told at run time only, to the own framework: no import resolves it. */
        BOOLEAN (NTAPI *none)(VOID) = (BOOLEAN (NTAPI *)(VOID))
            CALL(PVOID (*)(PUNICODE_STRING), "MmGetSystemRoutineAddress")(uni("WkKmdfHasNoObjectSecurity"));
        CHECK(none && none() && !WkLoaderLookup("ntoskrnl.exe", "WkKmdfHasNoObjectSecurity"));
    }

    CHECK(find("ZwLoadDriver") != NULL);
    CHECK(CALL(NTSTATUS (NTAPI *)(PUNICODE_STRING), "ZwLoadDriver")(uni("Disk")) == STATUS_NOT_IMPLEMENTED);
    CHECK(CALL(NTSTATUS (NTAPI *)(PUNICODE_STRING), "ZwLoadDriver")(NULL) == STATUS_NOT_IMPLEMENTED);
    CHECK(CALL(NTSTATUS (NTAPI *)(PUNICODE_STRING), "ZwLoadDriver")((PUNICODE_STRING)1) == STATUS_NOT_IMPLEMENTED);

    CHECK(CALL(NTSTATUS (*)(PDEVICE_OBJECT, PUNICODE_STRING, PDEVICE_OBJECT *), "IoAttachDevice")(high, uni("\\Device\\None"), &attached) == STATUS_OBJECT_NAME_NOT_FOUND && !attached);
    CHECK(CALL(NTSTATUS (*)(PDEVICE_OBJECT, PUNICODE_STRING, PDEVICE_OBJECT *), "IoAttachDevice")(high, uni("\\Device\\Low"), &attached) == STATUS_SUCCESS && attached == low &&
          low->AttachedDevice == high);
    CHECK(CALL(NTSTATUS (*)(PDEVICE_OBJECT, PUNICODE_STRING, PDEVICE_OBJECT *), "IoAttachDevice")(high, uni("\\Device\\Low"), &attached) == STATUS_NO_SUCH_DEVICE && !attached);
    CALL(VOID (*)(PDEVICE_OBJECT), "IoDetachDevice")(low);
    WvIoDeleteDevice(high);
    WvIoDeleteDevice(low);

    CHECK(!CALL(PVOID (*)(PVOID, UCHAR), "IoAllocateErrorLogEntry")(NULL, 1));
    /* Over the largest entry: none (record 0212, section 3). */
    CHECK(!CALL(PVOID (*)(PVOID, UCHAR), "IoAllocateErrorLogEntry")(NULL, ERROR_LOG_MAXIMUM_SIZE + 1));
    entry = CALL(PVOID (*)(PVOID, UCHAR), "IoAllocateErrorLogEntry")(NULL, ERROR_LOG_MAXIMUM_SIZE);
    CHECK(entry != NULL);
    if (entry) CALL(VOID (*)(PVOID), "IoFreeErrorLogEntry")(entry);
    before = blocksOut;
    entry = CALL(PVOID (*)(PVOID, UCHAR), "IoAllocateErrorLogEntry")(NULL, sizeof(IO_ERROR_LOG_PACKET));
    entry->ErrorCode = (NTSTATUS)0xc0040001;
    CALL(VOID (*)(PVOID), "IoWriteErrorLogEntry")(entry);
    CHECK(!strcmp(debugText, "WINWDM: error log entry c0040001\r\n") && blocksOut == before);
    /* An entry that is not written is freed, and nothing is printed. */
    before = blocksOut;
    debugText[0] = 0;
    entry = CALL(PVOID (*)(PVOID, UCHAR), "IoAllocateErrorLogEntry")(NULL, sizeof(IO_ERROR_LOG_PACKET));
    CHECK(entry && blocksOut == before + 1);
    CALL(VOID (*)(PVOID), "IoFreeErrorLogEntry")(entry);
    CHECK(blocksOut == before && !debugText[0]);
    WkRtlPureCall();
    CHECK(bugCode == 0x1e);
}

/* ------------------------------------------------------------- sections */

static ULONG mapBase, mapBytes, maps;
static int mapFails;
/* As Windows 95 seems to: a range within one mapped before gets its address. */
static int mapShares;
static struct { ULONG Physical, Bytes, Linear; } mapped[32];
static unsigned mappedCount;
static void (*whileMapping)(void);     /* called once: another caller, the list being free */
PVOID WkPlatMapPhysical(ULONG physical, ULONG bytes)
{
    void (*hook)(void) = whileMapping;
    CHECK(!masked);
    if (mapFails) return NULL;
    whileMapping = NULL;
    if (hook) hook();
    mapBase = physical;
    mapBytes = bytes;
    if (mapShares) {
        unsigned i;
        ++maps;
        for (i = 0; i < mappedCount; ++i)
            if (physical >= mapped[i].Physical && physical + bytes <= mapped[i].Physical + mapped[i].Bytes)
                return (PVOID)(ULONG_PTR)(mapped[i].Linear + (physical - mapped[i].Physical));
        CHECK(mappedCount < sizeof(mapped) / sizeof(mapped[0]));
        mapped[mappedCount].Physical = physical;
        mapped[mappedCount].Bytes = bytes;
        mapped[mappedCount].Linear = 0x40000000u + 0x1000000u * mappedCount;
        return (PVOID)(ULONG_PTR)mapped[mappedCount++].Linear;
    }
    return (PVOID)(ULONG_PTR)(0xc1000000u + 0x1000000u * maps++);
}

/* Views over kept mappings (design record 0185, section 5.3). */
typedef NTSTATUS (*VIEW_MAP)(HANDLE, HANDLE, PVOID *, ULONG_PTR, SIZE_T, PLARGE_INTEGER, PSIZE_T, SECTION_INHERIT, ULONG, ULONG);
static HANDLE viewSection;
static PUCHAR view(ULONG physical, ULONG bytes)
{
    PVOID base = NULL;
    LARGE_INTEGER offset;
    SIZE_T size = bytes;
    offset.QuadPart = physical;
    CHECK(CALL(VIEW_MAP, "ZwMapViewOfSection")(viewSection, (HANDLE)(LONG_PTR)-1, &base, 0, 0, &offset, &size, 1, 0, 4) ==
          STATUS_SUCCESS && size == bytes && offset.QuadPart == physical && base);
    return base;
}
static NTSTATUS unview(PUCHAR address)
{
    return CALL(NTSTATUS (*)(HANDLE, PVOID), "ZwUnmapViewOfSection")((HANDLE)(LONG_PTR)-1, address);
}
static PUCHAR innerView;
static void mapMeanwhile(void) { innerView = view(0xd0200000u, 0x20000); }

static void keptMappings(HANDLE section)
{
    PUCHAR whole, part, second, third;
    ULONG made, i;
    viewSection = section;
    /* A mapping let go serves what it contains, at the right place. */
    whole = view(0xd0000000u, 0x100000);
    made = maps;
    CHECK(unview(whole + 0xfffff) == STATUS_SUCCESS);
    for (i = 0; i < 200; ++i) {
        ULONG at = (i % 16) << 16, bytes = 0x100000 - at - ((i % 7) << 12);
        part = view(0xd0000000u + at, bytes);
        CHECK(part == whole + at && maps == made);
        /* Past the view, in the rest of the mapping, there is no view. */
        CHECK(unview(part + bytes) == STATUS_NOT_MAPPED_VIEW);
        if (at) CHECK(unview(part - 1) == STATUS_NOT_MAPPED_VIEW);
        CHECK(unview(part + bytes - 1) == STATUS_SUCCESS && unview(part) == STATUS_NOT_MAPPED_VIEW);
    }
    /* One open view a mapping: the same base, unequal lengths and an
     * overlap get addresses of their own, let go by any address inside. */
    for (i = 0; i < 2; ++i) {
        whole = view(0xd0000000u, 0x100000);
        part = view(0xd0000000u, 0x20000);
        second = view(0xd0010000u, 0x30000);
        CHECK(whole != part && part != second && (part < whole || part >= whole + 0x100000) &&
              (second < whole || second >= whole + 0x100000) && (second < part || second >= part + 0x20000));
        CHECK(maps == made + 2);       /* the second round finds all three again */
        CHECK(unview((i ? second : whole) + 0x10001) == STATUS_SUCCESS);
        CHECK(unview(part + 0x1ffff) == STATUS_SUCCESS);
        CHECK(unview((i ? whole : second) + 0x20002) == STATUS_SUCCESS);
        CHECK(unview(whole) == STATUS_NOT_MAPPED_VIEW && unview(part) == STATUS_NOT_MAPPED_VIEW &&
              unview(second) == STATUS_NOT_MAPPED_VIEW);
    }
    /* The smallest that will do is taken, the large one left. */
    part = view(0xd0000000u, 0x10000);
    third = view(0xd0000000u, 0x100000);
    CHECK(maps == made + 2 && unview(part) == STATUS_SUCCESS && unview(third) == STATUS_SUCCESS);
    /* Neither the bytes below nor above a mapping are its own. */
    part = view(0xcfff0000u, 0x20000);
    second = view(0xd00f0000u, 0x20000);
    CHECK(maps == made + 4 && unview(part) == STATUS_SUCCESS && unview(second) == STATUS_SUCCESS);
    /* Another caller maps the same range while the first is in the VMM. */
    whileMapping = mapMeanwhile;
    part = view(0xd0200000u, 0x20000);
    CHECK(maps == made + 6 && innerView != part);
    second = view(0xd0200000u, 0x20000);
    CHECK(maps == made + 7 && second != part && second != innerView);
    CHECK(unview(part) == STATUS_SUCCESS && unview(innerView) == STATUS_SUCCESS && unview(second) == STATUS_SUCCESS);
}

/* Open views that share addresses (section 5.3). */
static void sharedMappings(void)
{
    static const UCHAR orders[6][3] = { { 0, 1, 2 }, { 0, 2, 1 }, { 1, 0, 2 }, { 1, 2, 0 }, { 2, 0, 1 }, { 2, 1, 0 } };
    PUCHAR v[3], small, large;
    unsigned i, k;
    mapShares = 1;
    /* By their bases, in any order, each is let go; then none is left. */
    for (i = 0; i < 6; ++i) {
        v[0] = view(0xe0000000u, 0x100000);
        v[1] = view(0xe0000000u, 0x20000);
        v[2] = view(0xe0010000u, 0x30000);
        CHECK(v[1] == v[0] && v[2] == v[0] + 0x10000);
        for (k = 0; k < 3; ++k) CHECK(unview(v[orders[i][k]]) == STATUS_SUCCESS);
        for (k = 0; k < 3; ++k) CHECK(unview(v[k]) == STATUS_NOT_MAPPED_VIEW && unview(v[k] + 0x15000) == STATUS_NOT_MAPPED_VIEW);
    }
    /* The one that begins at the address, though a smaller one holds it. */
    (void)view(0xe1000000u, 0x200000);  /* the VMM knows the whole of it */
    large = view(0xe1010000u, 0x80000);
    small = view(0xe1000000u, 0x20000);
    CHECK(large == small + 0x10000 && unview(large) == STATUS_SUCCESS);
    CHECK(unview(small + 0x5000) == STATUS_SUCCESS);
    CHECK(unview(small + 0x180000) == STATUS_SUCCESS && unview(small) == STATUS_NOT_MAPPED_VIEW);
    /* From inside, the smallest: the two larger ones keep their base. */
    large = view(0xe2000000u, 0x100000);
    small = view(0xe2010000u, 0x20000);
    CHECK(small == large + 0x10000 && view(0xe2000000u, 0x100000) == large);
    CHECK(unview(large + 0x15000) == STATUS_SUCCESS);
    CHECK(unview(large) == STATUS_SUCCESS && unview(large) == STATUS_SUCCESS && unview(small) == STATUS_NOT_MAPPED_VIEW);
    /* Of two that begin there, the smaller: the larger one's tail is still open. */
    large = view(0xe3000000u, 0x100000);
    small = view(0xe3000000u, 0x20000);
    CHECK(small == large && unview(large) == STATUS_SUCCESS);
    CHECK(unview(large + 0x90000) == STATUS_SUCCESS && unview(small) == STATUS_NOT_MAPPED_VIEW);
    mapShares = 0;
}

static void sections(void)
{
    typedef NTSTATUS (*OPEN)(PHANDLE, ACCESS_MASK, POBJECT_ATTRIBUTES);
    typedef NTSTATUS (*MAP)(HANDLE, HANDLE, PVOID *, ULONG_PTR, SIZE_T, PLARGE_INTEGER, PSIZE_T, SECTION_INHERIT, ULONG, ULONG);
    typedef NTSTATUS (*UNMAP)(HANDLE, PVOID);
    OPEN open = CALL(OPEN, "ZwOpenSection");
    MAP map = CALL(MAP, "ZwMapViewOfSection");
    UNMAP unmap = CALL(UNMAP, "ZwUnmapViewOfSection");
    static WCHAR text[] = u"\\Device\\physicalmemory";
    const HANDLE self = (HANDLE)(LONG_PTR)-1;
    UNICODE_STRING name = { sizeof(text) - 2, sizeof(text), text };
    OBJECT_ATTRIBUTES oa;
    HANDLE a, b;
    PVOID base = NULL, again = NULL;
    LARGE_INTEGER offset;
    SIZE_T size = 0x2100;
    long before = blocksOut;
    memset(&oa, 0, sizeof(oa));
    oa.ObjectName = &name;
    name.Length -= 2;
    CHECK(open(&a, 0, &oa) == STATUS_OBJECT_NAME_NOT_FOUND && !a);
    name.Length += 2;
    CHECK(open(&a, 0, &oa) == STATUS_SUCCESS && open(&b, 0, &oa) == STATUS_SUCCESS && a != b);
    /* 64 KB down, the view longer by as much, whole pages. */
    offset.QuadPart = 0xfebf3010;
    CHECK(map(a, self, &base, 0, 0, &offset, &size, 1, 0, 4) == STATUS_SUCCESS && mapBase == 0xfebf0000u && mapBytes == 0x6000 &&
          offset.QuadPart == 0xfebf0000 && size == 0x6000 && base == (PVOID)(ULONG_PTR)0xc1000000u);
    CHECK(unmap(self, (PUCHAR)base + 0x6000) == STATUS_NOT_MAPPED_VIEW && unmap((HANDLE)4, base) == STATUS_INVALID_HANDLE);
    /* The VMM does not unmap: the same range comes back, another does not,
     * and neither does one still in use. */
    CHECK(unmap(self, (PUCHAR)base + 0x3010) == STATUS_SUCCESS && unmap(self, base) == STATUS_NOT_MAPPED_VIEW);
    CHECK(map(b, self, &again, 0, 0, &offset, &size, 1, 0, 4) == STATUS_SUCCESS && again == base && maps == 1);
    again = NULL;
    CHECK(map(b, self, &again, 0, 0, &offset, &size, 1, 0, 4) == STATUS_SUCCESS && again != base && maps == 2);
    CHECK(unmap(self, again) == STATUS_SUCCESS && unmap(self, base) == STATUS_SUCCESS);
    /* Refusals. */
    again = (PVOID)(ULONG_PTR)0x10000;
    CHECK(map(a, self, &again, 0, 0, &offset, &size, 1, 0, 4) == STATUS_CONFLICTING_ADDRESSES);
    again = NULL;
    CHECK(map(a, (HANDLE)8, &again, 0, 0, &offset, &size, 1, 0, 4) == STATUS_INVALID_HANDLE);
    CHECK(map(a, self, &again, 21, 0, &offset, &size, 1, 0, 4) == STATUS_INVALID_PARAMETER_4);
    CHECK(map(a, self, &again, 1, 0, &offset, &size, 1, 0, 4) == STATUS_NO_MEMORY);
    size = 0;
    CHECK(map(a, self, &again, 0, 0, &offset, &size, 1, 0, 4) == STATUS_INVALID_VIEW_SIZE);
    size = 0x1000;
    offset.QuadPart = 0x100000000LL;
    CHECK(map(a, self, &again, 0, 0, &offset, &size, 1, 0, 4) == STATUS_INVALID_VIEW_SIZE);
    offset.QuadPart = 0xfffff000u;
    CHECK(map(a, self, &again, 0, 0, &offset, &size, 1, 0, 4) == STATUS_SUCCESS && mapBase == 0xffff0000u && size == 0x10000);
    CHECK(unmap(self, again) == STATUS_SUCCESS);
    again = NULL;
    size = 0x1001;
    offset.QuadPart = 0xfffff000u;
    CHECK(map(a, self, &again, 0, 0, &offset, &size, 1, 0, 4) == STATUS_INVALID_VIEW_SIZE);
    mapFails = 1;
    size = 0x1000;
    offset.QuadPart = 0;
    CHECK(map(a, self, &again, 0, 0, &offset, &size, 1, 0, 4) == STATUS_NO_MEMORY && !again);
    mapFails = 0;
    CHECK(CALL(NTSTATUS (*)(HANDLE), "ZwClose")(a) == STATUS_SUCCESS && map(a, self, &again, 0, 0, &offset, &size, 1, 0, 4) == STATUS_INVALID_HANDLE);
    CHECK(CALL(NTSTATUS (*)(HANDLE), "ZwClose")(b) == STATUS_SUCCESS);
    CHECK(blocksOut == before + 3);    /* the three mappings' records stay */
    CHECK(open(&a, 0, &oa) == STATUS_SUCCESS);
    keptMappings(a);
    sharedMappings();
    CHECK(CALL(NTSTATUS (*)(HANDLE), "ZwClose")(a) == STATUS_SUCCESS);
}

/* The security descriptor cache's hooks (kernel/wdmsd.c): the locked pool,
 * and the backend's fast mutex, made ready at its first use, taken and
 * given back at PASSIVE_LEVEL as often as asked. */
static void descriptorHooks(void)
{
    long before = blocksOut;
    void *block = WkSdAllocate(40);
    int i;
    CHECK(block && blocksOut == before + 1);
    WkSdFree(block);
    CHECK(blocksOut == before);
    for (i = 0; i < 3; ++i) {
        WkSdLock();
        CHECK(WkIrql == APC_LEVEL);
        WkSdUnlock();
        CHECK(WkIrql == PASSIVE_LEVEL);
    }
}

static void powerRegistration(void)
{
    PVOID entry = WkPoRegisterSystemState(NULL, 0x80000001UL);
    CHECK(entry != NULL);
    WkPoUnregisterSystemState(entry);

    CHECK(WkPoRegisterSystemState(NULL, 0x10) == NULL);
    CHECK(powerBugChecks == 1);
    debugText[0] = 0;
    hideBugCheckEx = TRUE;
    CHECK(WkPoRegisterSystemState(NULL, 0x10) == NULL);
    hideBugCheckEx = FALSE;
    CHECK(powerBugChecks == 1);
    CHECK(strstr(debugText, "KeBugCheckEx 000000A0") != NULL);
}

static void criticalRegions(void)
{
    typedef VOID (NTAPI *REGION)(VOID);
    REGION enter = CALL(REGION, "KeEnterCriticalRegion");
    REGION leave = CALL(REGION, "KeLeaveCriticalRegion");
    long originalBlocks = blocksOut;
    vmmVersion = 0x030a;
    enter();
    CHECK(Wk600CriticalRegion(0) == 0 && blocksOut == originalBlocks);
    leave();
    CHECK(blocksOut == originalBlocks);

    vmmVersion = 0x0400;
    wdmLevel = WK_WDM_IMPLEMENTED_600;
    enter();
    CHECK(Wk600CriticalRegion(0) == 1);
    leave();
    CHECK(Wk600CriticalRegion(0) == 0 && blocksOut == originalBlocks);
    wdmLevel = WK_WDM_IMPLEMENTED;
}

#define CONTROLLER_TEST_IRQL WkIrql
#define CONTROLLER_TEST_ALLOW_ALLOC() (allocationsLeft = -1)
#define CONTROLLER_TEST_SET_IRQL(level) WkIrql = (level)
#include "controller_test.h"

static void controllerObjects(void)
{
    long before = blocksOut;
    allocationsLeft = 0;
    testController(find);
    allocationsLeft = -1;
    CHECK(blocksOut == before);
}

int main(void)
{
    WkSchedInitialize();
    criticalRegions();
    sections();
    removeLocks();
    powerRegistration();
    queueVersion(0x030a, FALSE);
    queueVersion(0x0403, TRUE);
    queueVersion(0x0400, TRUE);
    queues();
    controllerObjects();
    testHalBeep(findIn(WkBeepExports, "HalMakeBeep"));
    timers();
    idleDetection();
    sharing();
    lookasides();
    events();
    management();
    others();
    descriptorHooks();
    if (failures) { printf("%d of %d checks failed\n", failures, checks); return 1; }
    printf("PASS: %d WDM 1.10 service checks: remove locks waited for on the scheduler, device queues and StartIo with cancellation, "
           "I/O timers across stops and deletions, share access, lookaside lists, named events, WMI names and numbers, error log "
           "entries, MDLs, routine lookup, views of physical memory, the descriptor cache's hooks; nothing leaked.\n", checks);
    return 0;
}
