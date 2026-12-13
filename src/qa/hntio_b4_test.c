/* Native-service models for the batch b4 scalar wrappers.
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define WK_HOST
#define NTAPI
#define FALSE 0
#define TRUE 1
#define NonPagedPool 0
#define PagedPool 1
#define KEY_SET_VALUE 2
#define REG_SZ 1
#define STATUS_SUCCESS 0
#define STATUS_INVALID_PARAMETER (-1)
#define STATUS_INSUFFICIENT_RESOURCES (-2)
#define STATUS_OBJECT_NAME_COLLISION (-3)
#define STATUS_BUFFER_TOO_SMALL (-4)
#define STATUS_ACCESS_DENIED (-5)
#define STATUS_UNSUCCESSFUL (-6)
/* Termination handlers run in order here: no case raises. */
#define __try if (1)
#define __finally
#define WhHostOutsideBegin() FALSE
#define WhHostOutsideEnd(marked) ((void)(marked))
#define NT_SUCCESS(s) ((s) >= 0)
#define CHECK(c) do { ++checks; if (!(c)) { ++failures; puts(#c); } } while (0)

typedef void VOID, *PVOID, *HANDLE, *PDRIVER_OBJECT, *PDEVICE_OBJECT;
typedef unsigned char BOOLEAN, *PUCHAR;
typedef unsigned short WCHAR, USHORT, *PWCHAR, *PWSTR;
typedef unsigned long ULONG, *PULONG;
typedef size_t SIZE_T;
typedef int NTSTATUS, KIRQL;
typedef struct { USHORT Length, MaximumLength; PWCHAR Buffer; } UNICODE_STRING, *PUNICODE_STRING;
typedef struct WH_EXTENSION {
    struct WH_EXTENSION *Next;
    PVOID Id;
    ULONG Size;
} WH_EXTENSION;
typedef struct { WH_EXTENSION *Extensions; } WH_DRIVER;
static WH_DRIVER driver;
static int checks, failures, locked, WhGlobalLock, treeLock, opened, closed, writes, failWrite;
static int inAllocate, interleave, id;
ULONG WhNtVersion = 0x0400;
static union { PVOID Alignment; unsigned char Bytes[0x178 + sizeof(PVOID)]; } current;

static NTSTATUS NTAPI ioAllocateDriverObjectExtension(PDRIVER_OBJECT, PVOID, ULONG, PVOID *);
static PVOID WhAlloc(int pool, size_t bytes)
{
    PVOID data;
    CHECK(!locked);
    if (pool == NonPagedPool && interleave && !inAllocate) {
        inAllocate = 1;
        CHECK(ioAllocateDriverObjectExtension(&driver, &id, sizeof(ULONG), &data) == STATUS_SUCCESS);
        inAllocate = 0;
    }
    return malloc(bytes);
}
#define WhFree free
#define WhCopy memcpy
#define WhZero(p, n) memset(p, 0, n)
static WH_DRIVER *WhDriverFromObject(PDRIVER_OBJECT object)
{ return object == &driver ? &driver : NULL; }
static void KeAcquireSpinLock(int *lock, KIRQL *old)
{ CHECK((lock == &WhGlobalLock || lock == &treeLock) && !locked); *old = 0; locked = 1; }
static void KeReleaseSpinLock(int *lock, KIRQL old)
{ CHECK((lock == &WhGlobalLock || lock == &treeLock) && locked && old == 0); locked = 0; }
static PUCHAR currentThread(void) { return current.Bytes; }

static NTSTATUS WhOpenKeyAccess(HANDLE *key, HANDLE root, const WCHAR *name, BOOLEAN create, ULONG access)
{
    static const WCHAR setup[] = L"\\Registry\\Machine\\System\\Setup";
    CHECK(!root && create && access == KEY_SET_VALUE && !memcmp(name, setup, sizeof(setup)));
    ++opened;
    *key = &opened;
    return STATUS_SUCCESS;
}

static NTSTATUS WhSetValue(HANDLE key, const WCHAR *name, ULONG type, const VOID *data, ULONG bytes)
{
    static const WCHAR value[] = L"SystemPartition";
    static const WCHAR expected[] = L"Volume";
    CHECK(key == &opened && type == REG_SZ && !memcmp(name, value, sizeof(value)));
    CHECK(bytes == sizeof(expected) && !memcmp(data, expected, sizeof(expected)));
    ++writes;
    return failWrite ? STATUS_ACCESS_DENIED : STATUS_SUCCESS;
}
static void ZwClose(HANDLE key) { CHECK(key == &opened); ++closed; }

#define WkRtlAllocate malloc
#define WkSvcFree free
static NTSTATUS WkSvcDescription(PDEVICE_OBJECT device, ULONG bytes, PVOID buffer, PULONG needed)
{
    static const WCHAR description[] = L"Device";
    CHECK(device == &driver);
    *needed = sizeof(description);
    if (bytes < sizeof(description)) return STATUS_BUFFER_TOO_SMALL;
    memcpy(buffer, description, sizeof(description));
    return STATUS_SUCCESS;
}

typedef unsigned short *PUSHORT;
typedef unsigned char UCHAR;
typedef int BUS_DATA_TYPE;
typedef union {
    union {
        ULONG AsULONG;
        struct { unsigned int DeviceNumber : 5, FunctionNumber : 3; } bits;
    } u;
} PCI_SLOT_NUMBER;
typedef ULONG (*WH_BUS_DATA_OFFSET)(BUS_DATA_TYPE, ULONG, ULONG, PVOID, ULONG, ULONG);
#define PCIConfiguration 4
#define EisaConfiguration 1
/* The EISA offset route (wdxpeisabus.h) is not under test here. */
#define PASSIVE_LEVEL 0
#define KeGetCurrentIrql() 0
#define WkXpReadEisaOffset(r, a, f, b, s, p, o, l) 0UL
static BOOLEAN rawPci;

static PVOID WhSystemRoutine(const char *name)
{ CHECK(!strcmp(name, "HalGetBusDataByOffset")); return NULL; }
static BOOLEAN pciLegacyCall(BUS_DATA_TYPE type, ULONG bus, ULONG slot)
{ CHECK(type == PCIConfiguration && bus == 0 && slot == 0); return rawPci; }
static ULONG HalGetBusData(BUS_DATA_TYPE type, ULONG bus, ULONG slot, PVOID buffer, ULONG length)
{
    ULONG count = length < 2 ? length : 2;
    CHECK(type == PCIConfiguration && bus == 0 && slot == 0);
    memset(buffer, 0xff, count);
    return count;
}
static ULONG configRead(ULONG bus, ULONG device, ULONG function, PVOID buffer, ULONG offset, ULONG length)
{
    CHECK(bus == 0 && device == 0 && function == 0 && offset == 0 && length == 2);
    memset(buffer, 0xff, 2);
    return 2;
}

typedef unsigned long long ULONGLONG;
typedef uintptr_t ULONG_PTR;
typedef int KEVENT;
typedef void *PKTHREAD;
typedef struct { PDEVICE_OBJECT Pdo; ULONG Number; } WH_NODE;
typedef struct { USHORT Version, Size; ULONG Payload; } NOTICE;
#define FIELD_OFFSET(type, field) offsetof(type, field)
#define STATUS_NOT_SUPPORTED (-6)
#define STATUS_INVALID_DEVICE_REQUEST (-7)
#define STATUS_PENDING 0x103
#define KernelMode 0
#define NotificationEvent 0
#define IO_NO_INCREMENT 0
#define Executive 0
#define RtlCopyMemory memcpy
static int objectRefs, nodeRefs, workRefs, told, called, pnpQueued;
static WH_NODE node;
static int reporter, dispatcher;
static PVOID thread = &reporter;

void queueWorker(void) { CHECK(!locked); ++pnpQueued; }
static PKTHREAD KeGetCurrentThread(void) { return thread; }
static NTSTATUS WkNotifyCustomCheck(PVOID notice)
{ return notice && ((NOTICE *)notice)->Size == sizeof(NOTICE) ? STATUS_SUCCESS : STATUS_INVALID_PARAMETER; }
static WH_NODE *WhNodeFromDevice(PDEVICE_OBJECT device)
{
    if (device != node.Pdo) return NULL;
    ++nodeRefs;
    return &node;
}
static void WhNodeRelease(WH_NODE *n) { CHECK(n == &node && nodeRefs > 0); --nodeRefs; }
static NTSTATUS ObReferenceObjectByPointer(PVOID device, ULONG access, PVOID type, int mode)
{
    CHECK(device == node.Pdo && !access && !type && mode == KernelMode);
    ++objectRefs;
    return STATUS_SUCCESS;
}
static void ObDereferenceObject(PVOID device) { CHECK(device == node.Pdo && objectRefs > 0); --objectRefs; }
static WH_DRIVER *WhHoldDriverWork(PVOID callback) { CHECK(callback != NULL); ++workRefs; return &driver; }
static void WhDropDriverWork(WH_DRIVER *owner)
{ if (owner) { CHECK(owner == &driver && workRefs > 0); --workRefs; } }
static void KeInitializeEvent(KEVENT *event, int type, int state)
{ CHECK(type == NotificationEvent); *event = state; }
static void KeSetEvent(KEVENT *event, int increment, int wait)
{ CHECK(!increment && !wait && !locked); *event = TRUE; }
static int KeWaitForSingleObject(PVOID event, int reason, int mode, int alert, PVOID timeout);
/* The PnP lock an asynchronous report is told under. */
static int pnpHeld, pnpTaken, toldLocked;
static void WhPnpLock(void) { CHECK(!pnpHeld && !locked); pnpHeld = 1; ++pnpTaken; }
static void WhPnpUnlock(void) { CHECK(pnpHeld); pnpHeld = 0; }
static NTSTATUS WkNotifyCustom(PVOID target, PVOID structure)
{
    const NOTICE *notice = structure;
    CHECK(target == (PVOID)(ULONG_PTR)(node.Number + 1) && notice->Payload == 123 && notice->Version == 1);
    CHECK(thread == &dispatcher && objectRefs >= 1 && nodeRefs == objectRefs && !locked);
    ++told;
    toldLocked += pnpHeld;
    return STATUS_ACCESS_DENIED;
}

#include "hntio_b4_under_test.h"

static int KeWaitForSingleObject(PVOID event, int reason, int mode, int alert, PVOID timeout)
{
    CHECK(reason == Executive && mode == KernelMode && !alert && !timeout && !locked);
    thread = &dispatcher;
    drainCustom(FALSE);
    thread = &reporter;
    CHECK(*(KEVENT *)event);
    return STATUS_SUCCESS;
}

static void reportDone(PVOID context)
{
    CHECK(context == &called && thread == &dispatcher && workRefs == 1 && objectRefs == 1 && told == 2 && pnpHeld);
    ++called;
}

static void reports(void)
{
    NOTICE notice = { 2, sizeof(NOTICE), 123 };
    node.Pdo = &node;
    node.Number = 5;
    customThread = &dispatcher;
    customAvailable = TRUE;
    CHECK(WhQueueCustom(node.Pdo, &notice, NULL, NULL, TRUE) == STATUS_INVALID_DEVICE_REQUEST);
    CHECK(WhQueueCustom(node.Pdo, &notice, reportDone, &called, FALSE) == STATUS_INVALID_DEVICE_REQUEST);
    CHECK(!customFirst && !objectRefs && !nodeRefs && !workRefs);
    notice.Version = 1;
    CHECK(WhQueueCustom(node.Pdo, &notice, NULL, NULL, TRUE) == STATUS_ACCESS_DENIED);
    CHECK(told == 1 && !customFirst && !customRunning[FALSE] && !customRunning[TRUE] && !objectRefs && !nodeRefs && !pnpTaken);
    CHECK(WhQueueCustom(node.Pdo, &notice, reportDone, &called, FALSE) == STATUS_SUCCESS);
    /* The asynchronous report waits for the PnP worker, not the thread. */
    CHECK(asyncFirst && !customFirst && pnpQueued == 1 && objectRefs == 1 && nodeRefs == 1 && workRefs == 1 && !called);
    notice.Payload = 0;
    thread = &dispatcher;
    drainCustom(FALSE);
    CHECK(asyncFirst && !called && told == 1);
    WhPnpLock();                        /* as the PnP worker does */
    drainCustom(TRUE);
    WhPnpUnlock();
    thread = &reporter;
    CHECK(told == 2 && called == 1 && !objectRefs && !nodeRefs && !workRefs && !asyncFirst && !customRunning[FALSE] && !customRunning[TRUE]);
    CHECK(pnpTaken == 1 && toldLocked == 1 && !pnpHeld);

    customAvailable = FALSE;
    customThread = NULL;                /* no notification thread: the PnP worker drains */
    customReady = FALSE;
    notice.Payload = 123;
    CHECK(WhQueueCustom(node.Pdo, &notice, NULL, NULL, TRUE) == STATUS_NOT_SUPPORTED);
    CHECK(WhQueueCustom(node.Pdo, &notice, NULL, NULL, FALSE) == STATUS_SUCCESS);
    CHECK(pnpQueued == 2 && asyncFirst && !customFirst && !customReady);
    if (asyncFirst) {
        thread = &dispatcher;
        WhPnpLock();
        drainCustom(TRUE);
        WhPnpUnlock();
        thread = &reporter;
    }
    CHECK(told == 3 && !objectRefs && !nodeRefs && !workRefs && !asyncFirst && !customRunning[FALSE] && !customRunning[TRUE]);
    CHECK(pnpTaken == 2 && toldLocked == 2);

    /* A synchronous report from a PnP lock holder, queued behind an
     * asynchronous one, is told at once: the thread never waits for the lock. */
    customAvailable = TRUE;
    customThread = &dispatcher;
    WhPnpLock();
    CHECK(WhQueueCustom(node.Pdo, &notice, NULL, NULL, FALSE) == STATUS_SUCCESS);
    CHECK(WhQueueCustom(node.Pdo, &notice, NULL, NULL, TRUE) == STATUS_ACCESS_DENIED);
    CHECK(told == 4 && asyncFirst && !customFirst);
    WhPnpUnlock();
    thread = &dispatcher;
    WhPnpLock();
    drainCustom(TRUE);
    WhPnpUnlock();
    thread = &reporter;
    CHECK(told == 5 && !asyncFirst && !objectRefs && !nodeRefs && !workRefs);
}

static void emptySlots(void)
{
    static const ULONG offsets[] = { 0, 1, 2, 4, 0 };
    static const ULONG counts[] = { 2, 1, 0, 0, 1 };
    unsigned int route, i, j;
    UCHAR buffer[4];
    for (route = 0; route < 2; ++route) {
        rawPci = (BOOLEAN)route;
        for (i = 0; i < sizeof(offsets) / sizeof(offsets[0]); ++i) {
            ULONG length = i == 4 ? 1 : sizeof(buffer);
            memset(buffer, 0x55, sizeof(buffer));
            CHECK(WhHalGetBusDataByOffset(PCIConfiguration, 0, 0, buffer, offsets[i], length) == counts[i]);
            for (j = 0; j < sizeof(buffer); ++j) CHECK(buffer[j] == (j < counts[i] ? 0xff : 0x55));
        }
    }
}

int main(void)
{
    WCHAR volume[] = L"VolumeX";
    WCHAR ref[] = L"Link";
    UNICODE_STRING name = {12, 12, volume}, link = {8, 10, ref}, out = {0, 0, NULL};
    ULONG idle = 230;
    PVOID extension = NULL, top = &top;
    static const ULONG versions[] = { 0x0310, 0x0350, 0x0351, 0x0400 };
    static const ULONG offsets[] = { 0x178, 0x168, 0x18, 0x18 };
    unsigned int i;

    poSetDeviceBusy(&idle);
    CHECK(idle == 0);
    for (i = 0; i < sizeof(versions) / sizeof(versions[0]); ++i) {
        WhNtVersion = versions[i];
        memset(current.Bytes, 0, sizeof(current.Bytes));
        memcpy(current.Bytes + offsets[i], &top, sizeof(top));
        CHECK(ioGetInitialStack() == top);
    }

    interleave = 1;
    CHECK(ioAllocateDriverObjectExtension(&driver, &id, sizeof(ULONG), &extension) == STATUS_OBJECT_NAME_COLLISION);
    interleave = 0;
    CHECK(!extension && driver.Extensions && !driver.Extensions->Next);
    extension = ioGetDriverObjectExtension(&driver, &id);
    CHECK(extension && *(PULONG)extension == 0 && !ioGetDriverObjectExtension(&driver, &checks));
    while (driver.Extensions) {
        WH_EXTENSION *entry = driver.Extensions;
        driver.Extensions = entry->Next;
        free(entry);
    }

    CHECK(ioSetSystemPartition(&name) == STATUS_SUCCESS);
    failWrite = 1;
    CHECK(ioSetSystemPartition(&name) == STATUS_ACCESS_DENIED);
    CHECK(opened == 2 && closed == 2 && writes == 2);
    name.Length = 11;
    CHECK(ioSetSystemPartition(&name) == STATUS_INVALID_PARAMETER && opened == 2);

    CHECK(ioWMISuggestInstanceName(NULL, &link, TRUE, &out) == STATUS_INVALID_PARAMETER);
    free(out.Buffer);
    out.Buffer = NULL;
    CHECK(ioWMISuggestInstanceName(&driver, &link, FALSE, &out) == STATUS_INVALID_PARAMETER);
    free(out.Buffer);
    out.Buffer = NULL;
    CHECK(ioWMISuggestInstanceName(NULL, &link, FALSE, &out) == STATUS_SUCCESS);
    CHECK(out.Buffer && out.Length == link.Length && !memcmp(out.Buffer, ref, sizeof(ref)));
    free(out.Buffer);

    reports();
    emptySlots();
    printf("hntio_b4_test: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
