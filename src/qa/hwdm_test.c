/* Native-service models for the actual host MDL and cache wrappers.
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>
#include "../host/hpure.h"
#define CHECK(x) do { ++checks; if (!(x)) { ++failures; printf("FAIL line %d: %s\n", __LINE__, #x); } } while (0)
static int checks, failures, blocks, failAlloc, unmapped, unlocked, freed;
typedef void VOID, *PVOID;
typedef unsigned long ULONG;
typedef int BOOLEAN, KIRQL, KSPIN_LOCK, NTSTATUS;
#define NTAPI
#define TRUE 1
#define FALSE 0
#define NonPagedPool 0
#define SynchronizationEvent 0
#define STATUS_SUCCESS 0
#define STATUS_INVALID_PARAMETER_2 (-2)
#define STATUS_INSUFFICIENT_RESOURCES (-3)
#define PAGE_SIZE 4096
#define PAGE_SHIFT 12
#define MDL_MAPPED_TO_SYSTEM_VA 1
#define MDL_PAGES_LOCKED 2
#define MDL_PARTIAL 4
#define MDL_SOURCE_IS_NONPAGED_POOL 8
#define MDL_PARENT_MAPPED_SYSTEM_VA 16
typedef struct { void *StartVa, *MappedSystemVa; ULONG ByteOffset, ByteCount, MdlFlags; ULONG Frames[8]; } MDL, *PMDL;
#define MmGetMdlPfnArray(m) ((m)->Frames)
typedef struct { int Count, Contention; void *Owner; pthread_mutex_t Event; } FAST_MUTEX;
static pthread_mutex_t gate = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t changed = PTHREAD_COND_INITIALIZER;
static int initializing, proceed, ready, entries;
static void KeInitializeEvent(pthread_mutex_t *event, int type, int state)
{
    (void)type; (void)state;
    pthread_mutex_lock(&gate);
    initializing = 1;
    pthread_cond_broadcast(&changed);
    while (!proceed) pthread_cond_wait(&changed, &gate);
    pthread_mutex_unlock(&gate);
    pthread_mutex_init(event, NULL);
}
static void WhExAcquireFastMutex(FAST_MUTEX *mutex)
{
    pthread_mutex_lock(&mutex->Event);
    CHECK(ready && mutex->Count == 1);
}
static void WhExReleaseFastMutex(FAST_MUTEX *mutex) { pthread_mutex_unlock(&mutex->Event); }
static void *ExAllocatePool(int type, size_t bytes)
{
    (void)type;
    if (failAlloc) return NULL;
    ++blocks;
    return calloc(1, bytes);
}
static void ExFreePool(void *p) { if (p) { --blocks; free(p); } }
static void KeAcquireSpinLock(KSPIN_LOCK *lock, KIRQL *old) { (void)lock; *old = 0; }
static void KeReleaseSpinLock(KSPIN_LOCK *lock, KIRQL old) { (void)lock; (void)old; }
static WH_SPAN mappedSpan, lockedSpan;
static ULONG mappedFrames[8], lockedFrames[8], mappedPages;
static int mappingLive;
static void MmUnmapLockedPages(PVOID base, PMDL m)
{
    ULONG n = m->ByteCount ? (m->ByteOffset + m->ByteCount + 4095) / 4096 : 0;
    CHECK(mappingLive && base == mappedSpan.MappedVa && m->StartVa == mappedSpan.StartVa);
    CHECK(m->ByteOffset == mappedSpan.ByteOffset && m->ByteCount == mappedSpan.ByteCount && n == mappedPages);
    CHECK(!memcmp(m->Frames, mappedFrames, n * sizeof(ULONG)));
    mappingLive = 0; unmapped += n;
    m->MappedSystemVa = NULL; m->MdlFlags &= ~MDL_MAPPED_TO_SYSTEM_VA;
}
static void MmUnlockPages(PMDL m)
{
    CHECK(!mappingLive && m->StartVa == lockedSpan.StartVa && m->ByteOffset == lockedSpan.ByteOffset);
    CHECK(m->ByteCount == lockedSpan.ByteCount && !memcmp(m->Frames, lockedFrames, 4 * sizeof(ULONG)));
    ++unlocked; m->MdlFlags &= ~MDL_PAGES_LOCKED;
}
static void IoFreeMdl(PMDL m) { (void)m; CHECK(!mappingLive); ++freed; }
#include "hwdm_under_test.h"
static unsigned char memory[32768], mapping[32768];
static void mapNow(PMDL m)
{
    CHECK(!mappingLive);
    m->MappedSystemVa = mapping + m->ByteOffset;
    m->MdlFlags |= MDL_MAPPED_TO_SYSTEM_VA;
    mappedSpan = spanOf(m);
    mappedPages = spanPagesOf(&mappedSpan);
    memcpy(mappedFrames, m->Frames, mappedPages * sizeof(ULONG));
    mappingLive = 1;
}
static void setup(PMDL m)
{
    ULONG i;
    memset(m, 0, sizeof(*m));
    m->StartVa = memory; m->ByteOffset = 256; m->ByteCount = 3 * 4096;
    m->MdlFlags = MDL_PAGES_LOCKED;
    for (i = 0; i < 4; ++i) m->Frames[i] = 100 + i;
    lockedSpan = spanOf(m); memcpy(lockedFrames, m->Frames, sizeof(lockedFrames));
}
static void sequences(void)
{
    int remap, ending;
    for (remap = 0; remap < 2; ++remap) for (ending = 0; ending < 3; ++ending) {
        MDL m;
        WH_SPAN now;
        int expected = 0, before = unmapped, unlockBefore = unlocked;
        setup(&m);
        if (remap) mapNow(&m);
        CHECK(mmAdvanceMdl(&m, 4096) == 0);
        if (remap) { expected += mappedPages; mmUnmapLockedPages(m.MappedSystemVa, &m); }
        mapNow(&m); expected += mappedPages;
        CHECK(mmAdvanceMdl(&m, 4096) == 0);
        now = spanOf(&m);
        if (ending == 0) {
            mmUnmapLockedPages(m.MappedSystemVa, &m);
            CHECK(m.StartVa == now.StartVa && m.ByteOffset == now.ByteOffset && m.ByteCount == now.ByteCount && m.Frames[0] == 102);
            mmUnlockPages(&m); ioFreeMdl(&m);
        } else if (ending == 1) { mmUnlockPages(&m); ioFreeMdl(&m); }
        else { ioFreeMdl(&m); CHECK(unlocked == unlockBefore); }
        CHECK(unmapped - before == expected && blocks == 0 && advanced == NULL);
    }
    {
        MDL m;
        setup(&m); failAlloc = 1;
        CHECK(mmAdvanceMdl(&m, 4096) == STATUS_INSUFFICIENT_RESOURCES);
        CHECK(m.StartVa == lockedSpan.StartVa && m.ByteCount == lockedSpan.ByteCount && m.Frames[0] == 100 && !advanced);
        failAlloc = 0;
        mmUnlockPages(&m); ioFreeMdl(&m);
    }
}
static void *initialize(void *unused)
{
    (void)unused; sdInitialize();
    pthread_mutex_lock(&gate); ready = 1; pthread_cond_broadcast(&changed); pthread_mutex_unlock(&gate);
    return NULL;
}
static void *firstCall(void *unused)
{
    (void)unused;
    pthread_mutex_lock(&gate);
    while (!ready) pthread_cond_wait(&changed, &gate);
    pthread_mutex_unlock(&gate);
    WkSdLock(); ++entries; WkSdUnlock();
    return NULL;
}
int main(void)
{
    pthread_t init, callers[2];
    void *p;
    pthread_create(&init, NULL, initialize, NULL);
    pthread_mutex_lock(&gate);
    while (!initializing) pthread_cond_wait(&changed, &gate);
    pthread_mutex_unlock(&gate);
    pthread_create(&callers[0], NULL, firstCall, NULL);
    pthread_create(&callers[1], NULL, firstCall, NULL);
    pthread_mutex_lock(&gate);
    CHECK(!ready && entries == 0); /* initialization suspended: hosted entry unavailable */
    proceed = 1; pthread_cond_broadcast(&changed); pthread_mutex_unlock(&gate);
    pthread_join(init, NULL); pthread_join(callers[0], NULL); pthread_join(callers[1], NULL);
    CHECK(entries == 2);
    p = WkSdAllocate(32); CHECK(p && blocks == 1); WkSdFree(p);
    sequences();
    printf("hwdm_test: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
