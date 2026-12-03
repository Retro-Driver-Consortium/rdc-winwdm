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
#include "wdmsvc.h"
#include "wdmsd.h"

static int failures, checks;
#define CHECK(c) do { ++checks; if (!(c)) { ++failures; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

/* ---------------------------------------------------------- the platform */

static ULONG clockMs = 1000;
static long blocksOut;
static int allocationsLeft = -1;       /* -1: no limit */
static char debugText[256];

ULONG WkPlatMilliseconds(VOID) { return clockMs; }
ULONGLONG WkPlatBootSystemTime(VOID) { return 125000000000000000ULL; }
VOID WkPlatRequestPass(VOID) { }
VOID WkPlatArmTimer(ULONG ms) { (void)ms; }
ULONG WkPlatDisable(VOID) { return 0; }
ULONG WkPlatTickCount(BOOLEAN *armed) { *armed = FALSE; return 0; }
BOOLEAN WkPlatHalt(ULONG token, BOOLEAN *clockAdvanced)
{
    (void)token;
    (void)clockAdvanced;
    return FALSE;
}
VOID WkPlatRestore(ULONG t) { (void)t; }
VOID WkPlatDebug(PCSTR text) { snprintf(debugText, sizeof(debugText), "%s", text); }
VOID WkRegCloseKey(ULONG_PTR value) { (void)value; }
static ULONG portValue = 0x44332211, portWrites, portLast;
ULONG WkPlatPortRead(USHORT port, ULONG width) { CHECK(port == 0x3f8); return width == 1 ? portValue & 0xff : width == 2 ? portValue & 0xffff : portValue; }
VOID WkPlatPortWrite(USHORT port, ULONG width, ULONG value) { CHECK(port == 0x3f8 && width); ++portWrites; portLast = value; }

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
static ULONG bugCode;
static VOID NTAPI bugCheck(ULONG code) { bugCode = code; }
PVOID WkLoaderLookup(const char *module, const char *name)
{
    PVOID p;
    if (!strcmp(module, "hal.dll")) return !strcmp(name, "HalOnly") ? (PVOID)&portValue : NULL;
    if (!strcmp(name, "IoGetDeviceProperty")) return (PVOID)getProperty;
    if (!strcmp(name, "KeBugCheck")) return (PVOID)bugCheck;
    if (!(p = findIn(WkSchedExports, name)) && !(p = findIn(WkObjectExports, name)) && !(p = findIn(WkIoExports, name)) &&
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
static IO_REMOVE_LOCK lock;
static int removed;
static VOID remover(PVOID context)
{
    (void)context;
    CHECK(CALL(LOCK_ACQUIRE, "IoAcquireRemoveLockEx")(&lock, &lock, "", 1, sizeof(lock)) == STATUS_SUCCESS);
    CALL(LOCK_RELEASE, "IoReleaseRemoveLockAndWaitEx")(&lock, &lock, sizeof(lock));
    removed = 1;
}

static void removeLocks(void)
{
    PVOID thread;
    CALL(LOCK_INIT, "IoInitializeRemoveLockEx")(&lock, 0, 0, 0, sizeof(lock));
    CHECK(CALL(LOCK_ACQUIRE, "IoAcquireRemoveLockEx")(&lock, NULL, "", 1, sizeof(lock)) == STATUS_SUCCESS);
    CHECK(WkSchedCreateThread(remover, NULL, &thread) == STATUS_SUCCESS);
    advance(50);
    CHECK(!removed && lock.Common.Removed);
    CHECK(CALL(LOCK_ACQUIRE, "IoAcquireRemoveLockEx")(&lock, NULL, "", 1, sizeof(lock)) == STATUS_DELETE_PENDING);
    CALL(LOCK_RELEASE, "IoReleaseRemoveLockEx")(&lock, NULL, sizeof(lock));
    advance(20);
    CHECK(removed);
    WkObjectDereference(thread);
    CALL(LOCK_INIT, "IoInitializeRemoveLockEx")(&lock, 0, 0, 0, sizeof(lock));
    remover(NULL);                     /* nothing else held: no wait */
    CHECK(lock.Common.IoCount == 0);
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
    advance(2000);
    CHECK(ticks[1] <= 1 && ticks[0] == 3 && ticks[2] == 3 && blocksOut == before + 1);
    stopOnTick = 0;
    CALL(VOID (*)(PDEVICE_OBJECT), "IoStopTimer")(timed[2]);
    ticks[0] = ticks[2] = 0;
    advance(5000);
    CHECK(ticks[0] == 1 && !ticks[2]);
    /* After a full stop a start runs it again. */
    CALL(VOID (*)(PDEVICE_OBJECT), "IoStartTimer")(timed[2]);
    advance(1100);
    CHECK(ticks[2] == 1);
    CALL(VOID (*)(PDEVICE_OBJECT), "IoStopTimer")(timed[2]);
    CALL(VOID (*)(PDEVICE_OBJECT), "IoStopTimer")((PDEVICE_OBJECT)&driver);
    WvIoDeleteDevice(timed[0]);
    WvIoDeleteDevice(timed[2]);
    advance(1100);
    CHECK(blocksOut == before - 3);    /* the three devices and their entries */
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

static void lookasides(void)
{
    PAGED_LOOKASIDE_LIST p;
    NPAGED_LOOKASIDE_LIST n;
    PVOID blocks[6], again;
    long before = blocksOut;
    int i;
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
    memset(&n, 0xff, sizeof(n));
    CALL(INIT_NPAGED, "ExInitializeNPagedLookasideList")(&n, NULL, NULL, 0, 1, 7, 2);
    CHECK(n.L.Depth == 2 && n.L.Size >= sizeof(PVOID) && n.L.Type == NonPagedPool && n.L.Tag == 7 && !n.L.ListHead.Next && !n.Lock__ObsoleteButDoNotDelete);
    again = ((PVOID (*)(POOL_TYPE, SIZE_T, ULONG))n.L.Allocate)(n.L.Type, n.L.Size, n.L.Tag);
    ((VOID (*)(PVOID))n.L.Free)(again);
    CALL(VOID (*)(PNPAGED_LOOKASIDE_LIST), "ExDeleteNPagedLookasideList")(&n);
    CHECK(blocksOut == before);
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
    CHECK(CALL(BY_HANDLE, "ObReferenceObjectByHandle")(b, 0, *(PVOID *)find("ExEventObjectType"), KernelMode, &body, NULL) == STATUS_SUCCESS && body == f);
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
    first = CALL(LONGLONG (*)(PLARGE_INTEGER), "KeQueryPerformanceCounter")(&frequency);
    advance(250);
    CHECK(frequency.QuadPart == 10000000 && CALL(LONGLONG (*)(PLARGE_INTEGER), "KeQueryPerformanceCounter")(NULL) - first == 2500000);
    CALL(VOID (*)(VOID), "KeEnterCriticalRegion")();
    CALL(VOID (*)(VOID), "KeLeaveCriticalRegion")();
    CALL(VOID (*)(VOID), "KeFlushWriteBuffer")();
    CHECK(CALL(KPROCESSOR_MODE (*)(VOID), "ExGetPreviousMode")() == KernelMode);
    CHECK(CALL(ULONG (*)(ULONG, BOOLEAN), "ExSetTimerResolution")(1000, TRUE) == 100000);
    CHECK(CALL(NTSTATUS (*)(PVOID), "KeSaveFloatingPointState")(longs) == (NTSTATUS)0xc000014a);
    CHECK(CALL(PVOID (*)(PVOID), "MmLockPagableDataSection")(longs) == longs && CALL(PVOID (*)(PVOID), "MmPageEntireDriver")(longs) == longs);
    CALL(VOID (*)(PVOID), "MmLockPagableSectionByHandle")(longs);
    CHECK(!*(BOOLEAN *)find("Mm64BitPhysicalAddress") && *(BOOLEAN *)find("KdDebuggerNotPresent") && !*(BOOLEAN *)find("NlsMbCodePageTag"));
    CHECK((p = CALL(PVOID (*)(PVOID, ULONG), "PoRegisterSystemState")(NULL, 1)) != NULL && CALL(PVOID (*)(PVOID, ULONG), "PoRegisterSystemState")(p, 2) == p);
    CALL(VOID (*)(PVOID), "PoUnregisterSystemState")(p);
    CALL(VOID (*)(ULONG), "PoSetSystemState")(1);
    CHECK(CALL(NTSTATUS (*)(ULONG, PVOID, ULONG, PVOID, ULONG), "ZwPowerInformation")(0, NULL, 0, NULL, 0) == STATUS_NOT_IMPLEMENTED);
    CHECK(CALL(ULONG (*)(VOID), "MmQuerySystemSize")() == 0);
    p = CALL(PVOID (*)(POOL_TYPE, SIZE_T), "ExAllocatePoolWithQuota")(PagedPool, 8);
    CHECK(p && blocksOut == before + 1);
    WkPoolFree(p);

    CHECK(CALL(PMDL (*)(PMDL, PVOID, SIZE_T), "MmCreateMdl")(NULL, longs, 8) && mdlsMade == 1);
    memset(&mdl, 0xff, sizeof(mdl));
    CHECK(CALL(PMDL (*)(PMDL, PVOID, SIZE_T), "MmCreateMdl")(&mdl, (PVOID)0x12ffe, 4) == &mdl && mdl.StartVa == (PVOID)0x12000 && mdl.ByteOffset == 0xffe &&
          mdl.ByteCount == 4 && !mdl.Next && !mdl.MdlFlags && mdl.Size == (CSHORT)(sizeof(MDL) + 8));

    CHECK(CALL(PVOID (*)(PUNICODE_STRING), "MmGetSystemRoutineAddress")(uni("KeSetEvent")) == find("KeSetEvent") &&
          CALL(PVOID (*)(PUNICODE_STRING), "MmGetSystemRoutineAddress")(uni("HalOnly")) == (PVOID)&portValue &&
          !CALL(PVOID (*)(PUNICODE_STRING), "MmGetSystemRoutineAddress")(uni("NoSuchRoutine")) &&
          !CALL(PVOID (*)(PUNICODE_STRING), "MmGetSystemRoutineAddress")(NULL));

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
PVOID WkPlatMapPhysical(ULONG physical, ULONG bytes)
{
    if (mapFails) return NULL;
    mapBase = physical;
    mapBytes = bytes;
    return (PVOID)(ULONG_PTR)(0xc1000000u + 0x1000000u * maps++);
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
    CHECK(blocksOut == before + 3);    /* the three views' records stay */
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

int main(void)
{
    WkSchedInitialize();
    sections();
    removeLocks();
    queues();
    timers();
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
