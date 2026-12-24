/* Native calls used by the NT UUID wrapper, modeled for the host test.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <assert.h>
#include <pthread.h>
#include <stdint.h>
#include <string.h>
#include <wchar.h>
#include "../kernel/wdmrtl.h"

#define NTAPI
#define NTKERNELAPI
#define VOID void
#define FALSE 0
#define TRUE 1
#define PASSIVE_LEVEL 0
#define Executive 0
#define KernelMode 0
#define KEY_SET_VALUE 2
#define KEY_QUERY_VALUE 1
#define OBJ_CASE_INSENSITIVE 0x40
#define REG_OPTION_NON_VOLATILE 0
#define REG_DWORD 4
#define KeyValuePartialInformation 2
#define STATUS_SUCCESS 0
#define STATUS_UNSUCCESSFUL ((NTSTATUS)0xc0000001)
#define STATUS_OBJECT_TYPE_MISMATCH ((NTSTATUS)0xc0000024)
#define NT_SUCCESS(status) ((status) >= 0)
typedef int32_t NTSTATUS;
typedef unsigned long ULONG, ULONG_PTR;
typedef wchar_t WCHAR;
typedef unsigned char GUID[16];
typedef void *HANDLE, *PVOID;
typedef int BOOLEAN;
typedef const WCHAR *UNICODE_STRING, *OBJECT_ATTRIBUTES;
typedef struct { ULONG LowPart; long HighPart; } LARGE_INTEGER, *PLARGE_INTEGER;
typedef struct { ULONG TitleIndex, Type, DataLength; unsigned char Data[4]; } KEY_VALUE_PARTIAL_INFORMATION;
typedef enum { NotificationEvent, SynchronizationEvent } EVENT_TYPE;
typedef struct { int Signaled; } KEVENT;
#define InitializeObjectAttributes(o, n, a, h, sd) (*(o) = *(n))
#define RtlInitUnicodeString(out, value) (*(out) = (value))

static pthread_mutex_t testLock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t change = PTHREAD_COND_INITIALIZER;
static int irql, inWrite, allowWrite, waiterBlocked, waiterReturned;
static int opens, closes, writes, flushes, failWrite;
static ULONG stored, clockLow = 100;
static KEVENT *uuidGateEvent;
unsigned long WhNtVersion = 0x0400;
static NTSTATUS waitStatus;
static _Thread_local int apcDepth;

static VOID NTAPI enterRegion(VOID)
{
    assert(!irql && !apcDepth);
    ++apcDepth;
}

static VOID NTAPI leaveRegion(VOID)
{
    assert(apcDepth == 1);
    --apcDepth;
}

PVOID WhSystemRoutine(const char *name)
{
    if (!strcmp(name, "KeEnterCriticalRegion")) return (PVOID)enterRegion;
    assert(!strcmp(name, "KeLeaveCriticalRegion"));
    return (PVOID)leaveRegion;
}

BOOLEAN WhNt3RegionIsApproximate(void) { assert(0); return TRUE; }
PVOID WhNt3RegionOverride(BOOLEAN enter) { (void)enter; assert(0); return NULL; }

static VOID KeInitializeEvent(KEVENT *event, EVENT_TYPE type, int signaled)
{
    assert(type == SynchronizationEvent && signaled);
    uuidGateEvent = event;
    event->Signaled = signaled;
}

static NTSTATUS KeWaitForSingleObject(void *object, int reason, int mode, int alertable, void *timeout)
{
    assert(uuidGateEvent && object == uuidGateEvent && reason == Executive && mode == KernelMode);
    assert(!irql && !alertable && !timeout && apcDepth == 1);
    if (waitStatus != STATUS_SUCCESS) return waitStatus;
    pthread_mutex_lock(&testLock);
    while (!uuidGateEvent->Signaled) {
        waiterBlocked = 1;
        pthread_cond_broadcast(&change);
        pthread_cond_wait(&change, &testLock);
    }
    uuidGateEvent->Signaled = FALSE;
    pthread_mutex_unlock(&testLock);
    return STATUS_SUCCESS;
}

static long KeSetEvent(KEVENT *event, long increment, int wait)
{
    pthread_mutex_lock(&testLock);
    assert(event == uuidGateEvent && !event->Signaled && !increment && !wait && apcDepth == 1);
    event->Signaled = TRUE;
    pthread_cond_signal(&change);
    pthread_mutex_unlock(&testLock);
    return 0;
}

static NTSTATUS ZwOpenKey(HANDLE *key, ULONG access, OBJECT_ATTRIBUTES *path)
{
    assert(!irql && access == KEY_QUERY_VALUE && !uuidGateEvent->Signaled && apcDepth == 1);
    assert(!wcscmp(*path, L"\\Registry\\Machine\\Software\\WINWDM"));
    *key = key;
    ++opens;
    return 0;
}

static NTSTATUS WhCreateKey(HANDLE *key, ULONG access, OBJECT_ATTRIBUTES *path,
                          ULONG title, void *className, ULONG options, void *disposition)
{
    assert(access == KEY_SET_VALUE && !title && !className && !options && !disposition);
    return ZwOpenKey(key, KEY_QUERY_VALUE, path);
}

static NTSTATUS ZwQueryValueKey(HANDLE key, UNICODE_STRING *name, int infoClass,
                               void *buffer, ULONG size, ULONG *bytes)
{
    KEY_VALUE_PARTIAL_INFORMATION *info = buffer;
    assert(key && !irql && !uuidGateEvent->Signaled && size >= sizeof(*info));
    assert(!wcscmp(*name, L"UuidSequenceNumber") && infoClass == KeyValuePartialInformation);
    info->Type = REG_DWORD;
    info->DataLength = sizeof(stored);
    memcpy(info->Data, &stored, sizeof(stored));
    *bytes = sizeof(*info);
    return 0;
}

static NTSTATUS WhSetValueKey(HANDLE key, UNICODE_STRING *name, ULONG title,
                             ULONG type, const void *value, ULONG bytes)
{
    assert(key && !irql && !uuidGateEvent->Signaled && !title && type == REG_DWORD && apcDepth == 1);
    assert(bytes == sizeof(stored));
    assert(!wcscmp(*name, L"UuidSequenceNumber"));
    pthread_mutex_lock(&testLock);
    inWrite = 1;
    pthread_cond_broadcast(&change);
    while (!allowWrite) pthread_cond_wait(&change, &testLock);
    pthread_mutex_unlock(&testLock);
    ++writes;
    if (failWrite) return STATUS_OBJECT_TYPE_MISMATCH;
    memcpy(&stored, value, bytes);
    return 0;
}

static NTSTATUS WhFlushKey(HANDLE key)
{
    assert(key && !irql && !uuidGateEvent->Signaled);
    ++flushes;
    return 0;
}

static void ZwClose(HANDLE key)
{
    assert(key && !irql && !uuidGateEvent->Signaled);
    ++closes;
}

static int KeGetCurrentIrql(void) { return irql; }
static void KeQuerySystemTime(PLARGE_INTEGER time)
{
    assert(!uuidGateEvent->Signaled && apcDepth == 1);
    time->LowPart = clockLow;
    time->HighPart = 1;
}
static LARGE_INTEGER KeQueryPerformanceCounter(void *frequency)
{
    LARGE_INTEGER counter = {10, 0};
    assert(!frequency && !uuidGateEvent->Signaled);
    return counter;
}
void KeQueryTickCount(PLARGE_INTEGER ticks) { ticks->LowPart = 22; ticks->HighPart = 0; }
static void *currentThread(void) { return &testLock; }

typedef NTSTATUS (*UUID_CREATE)(GUID *uuid);
typedef struct { UUID_CREATE Create; GUID Value; NTSTATUS Status; int Second; } CALL;

static void *allocateUuid(void *context)
{
    CALL *call = context;
    call->Status = call->Create(&call->Value);
    assert(!apcDepth);
    if (call->Second) {
        pthread_mutex_lock(&testLock);
        waiterReturned = 1;
        pthread_cond_broadcast(&change);
        pthread_mutex_unlock(&testLock);
    }
    return NULL;
}

void *WkRtlAllocate(unsigned long bytes) { (void)bytes; return NULL; }
void WkRtlPureCall(void) { assert(0); }

void WhUuidInitialize(void);
static int testUuid(UUID_CREATE create)
{
    pthread_t threads[2];
    CALL first = {create, {0}, 0, 0}, second = {create, {0}, 0, 1};
    GUID failed, saved;
    ULONG sequence;
    int i;

    /* Mirror the startup call before making the routine available. */
    WhUuidInitialize();
    waitStatus = STATUS_UNSUCCESSFUL;
    assert(create(&failed) == STATUS_UNSUCCESSFUL);
    assert(!apcDepth && uuidGateEvent->Signaled && !opens);
    waitStatus = STATUS_SUCCESS;
    assert(pthread_create(&threads[0], NULL, allocateUuid, &first) == 0);
    pthread_mutex_lock(&testLock);
    while (!inWrite) pthread_cond_wait(&change, &testLock);
    assert(pthread_create(&threads[1], NULL, allocateUuid, &second) == 0);
    while (!waiterBlocked && !waiterReturned) pthread_cond_wait(&change, &testLock);
    assert(waiterBlocked && !waiterReturned);
    allowWrite = 1;
    pthread_cond_broadcast(&change);
    pthread_mutex_unlock(&testLock);
    for (i = 0; i < 2; ++i) assert(pthread_join(threads[i], NULL) == 0);
    assert(first.Status == 0x40020056 && second.Status == 0x40020056);
    assert(memcmp(first.Value, second.Value, sizeof(GUID)) != 0);
    assert(writes == 1 && flushes == 1 && opens == 2 && closes == 2);
    assert(uuidGateEvent->Signaled);

    sequence = stored;
    --clockLow;
    failWrite = 1;
    memset(failed, 0xa5, sizeof(failed));
    memcpy(saved, failed, sizeof(saved));
    assert(create(&failed) == (NTSTATUS)0xc000022d);
    assert(!apcDepth && !memcmp(failed, saved, sizeof(saved)) && stored == sequence);
    assert(opens == closes && flushes == 1);
    assert(uuidGateEvent->Signaled);
    failWrite = 0;
    assert(create(&failed) == 0x40020056);
    assert(!apcDepth && stored == sequence + 1 && writes == 3 && flushes == 2 && opens == closes);
    irql = 1;
    assert(create(&failed) == (NTSTATUS)0xc000022d);
    assert(!apcDepth && writes == 3 && flushes == 2 && opens == closes && uuidGateEvent->Signaled);
    return 0;
}
