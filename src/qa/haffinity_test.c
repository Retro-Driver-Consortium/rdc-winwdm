/* Host test of the pure pieces of the affinity work (design
 * record 0045): the arrival loop, the mask cut and the
 * attributes copy and forward (src/host/haffinity.h).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include "../host/haffinity.h"
#define NTAPI
#define VOID void
typedef uint32_t ULONG, KAFFINITY;
#include "../host/hactive.h"

static int failures, checks;
#define CHECK(c) do { ++checks; if (!(c)) { ++failures; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

static void maskCut(void)
{
    CHECK(WhAffinityMask(0) == 0);
    CHECK(WhAffinityMask(1) == 1);
    CHECK(WhAffinityMask(2) == 3);
    CHECK(WhAffinityMask(3) == 7);
    CHECK(WhAffinityMask(16) == 0xffffUL);
    CHECK(WhAffinityMask(31) == 0x7fffffffUL);
    CHECK(WhAffinityMask(32) == ~0UL);
    CHECK(WhAffinityMask(33) == ~0UL);
    CHECK(WhAffinityMask(~0UL) == ~0UL);
    /* The cut: the caller's mask and the active mask. */
    CHECK((0x3UL & WhAffinityMask(2)) == 3);
    CHECK((0xcUL & WhAffinityMask(2)) == 0);
    CHECK((0x80000000UL & WhAffinityMask(2)) == 0);
}

static KAFFINITY NTAPI liveNativeMask(VOID) { return 3; }

static void nativeMask(void)
{
    ULONG live = 0x80000004;
    CHECK(WhActiveMaskRva(0x2c51c08a, 0x000ca3d3) == 0xab920);
    CHECK(WhActiveMaskRva(0x2c921d20, 0x000c519c) == 0xa9430);
    CHECK(WhActiveMaskRva(0x37e8005b, 0x000e5e5d) == 0x4a6f0);
    CHECK(!WhActiveMaskRva(0x37e8005b, 0x000f52df));
    CHECK(WhActiveMaskValue(NULL, &live) == 0x80000004);
    live = 0x21;
    CHECK(WhActiveMaskValue(NULL, &live) == 0x21);
    CHECK(WhActiveMaskValue(liveNativeMask, &live) == 3);
    CHECK(WhActiveMaskValue(NULL, NULL) == 0);
}

/* Arrival after n looks: the (n+1)th look sees the processor. */
static int looks, waits;
static int arriveAfter;
static int arriveLook(void *context)
{
    (void)context;
    ++looks;
    return looks > arriveAfter;
}
static void arriveWait(void *context)
{
    (void)context;
    ++waits;
}

static void arrival(void)
{
    unsigned long taken = 99;
    looks = waits = 0; arriveAfter = 0;
    CHECK(WhAffinityArrive(arriveLook, arriveWait, NULL, &taken) && taken == 0 && looks == 1 && waits == 0);
    /* After one wait: two looks. */
    looks = waits = 0; arriveAfter = 1;
    CHECK(WhAffinityArrive(arriveLook, arriveWait, NULL, &taken) && taken == 1 && looks == 2 && waits == 1);
    /* After 16 waits: 17 looks. */
    looks = waits = 0; arriveAfter = 16;
    CHECK(WhAffinityArrive(arriveLook, arriveWait, NULL, &taken) && taken == 16 && looks == 17 && waits == 16);
    /* Never: 17 looks, 16 waits, not arrived. */
    looks = waits = 0; arriveAfter = 100;
    CHECK(!WhAffinityArrive(arriveLook, arriveWait, NULL, &taken) && taken == 16 && looks == 17 && waits == 16);
    /* Each call's count its own. */
    looks = waits = 0; arriveAfter = 0;
    CHECK(WhAffinityArrive(arriveLook, arriveWait, NULL, &taken) && taken == 0 && looks == 1 && waits == 0);
    /* waits untouched when not asked for. */
    looks = waits = 0; arriveAfter = 2;
    CHECK(WhAffinityArrive(arriveLook, arriveWait, NULL, NULL) && looks == 3 && waits == 2);
}

static void attributesCopy(void)
{
    WH_OBJECT_ATTRIBUTES a, copy, backup;
    void *out;
    memset(&a, 0xa5, sizeof(a));
    a.Attributes = 0x200UL | 0x1UL | 0x80000000UL;
    backup = a;
    memset(&copy, 0, sizeof(copy));
    /* NULL passes through. */
    CHECK(WhAttributesCopy(NULL, 0x0400, &copy) == NULL);
    /* A kernel of 5 or later: the caller's block, unchanged. */
    CHECK(WhAttributesCopy(&a, 0x0500, &copy) == &a);
    CHECK(WhAttributesCopy(&a, 0x0501, &copy) == &a);
    CHECK(copy.Length == 0);                     /* the storage not written */
    CHECK(memcmp(&a, &backup, sizeof(a)) == 0);
    /* Below 5: a copy with 0x200 cleared, every other field and bit kept. */
    out = WhAttributesCopy(&a, 0x0400, &copy);
    CHECK(out == &copy);
    CHECK(copy.Attributes == (a.Attributes & ~0x200UL));
    CHECK(copy.Length == a.Length && copy.RootDirectory == a.RootDirectory &&
          copy.ObjectName == a.ObjectName && copy.SecurityDescriptor == a.SecurityDescriptor &&
          copy.SecurityQualityOfService == a.SecurityQualityOfService);
    /* The caller's block is never written. */
    CHECK(memcmp(&a, &backup, sizeof(a)) == 0);
    /* 0x200 not set: nothing cleared, a copy still made below 5. */
    a.Attributes = 0x1UL;
    backup = a;
    out = WhAttributesCopy(&a, 0x0400, &copy);
    CHECK(out == &copy && copy.Attributes == 0x1UL && memcmp(&a, &backup, sizeof(a)) == 0);
    /* 0x200 alone: cleared to 0. */
    a.Attributes = 0x200UL;
    out = WhAttributesCopy(&a, 0x0310, &copy);
    CHECK(out == &copy && copy.Attributes == 0);
}

/* WhAttributesForward's fake native routine: records the pointer and the
 * block it was given, and returns a chosen status. */
static long forwardStatus;
static int forwardCalls;
static void *forwardPointer;
static WH_OBJECT_ATTRIBUTES forwardSaw;
static long forwardCall(void *context, void *attributes)
{
    (void)context;
    ++forwardCalls;
    forwardPointer = attributes;
    if (attributes) forwardSaw = *(const WH_OBJECT_ATTRIBUTES *)attributes;
    else memset(&forwardSaw, 0, sizeof(forwardSaw));
    return forwardStatus;
}

static void attributesForward(void)
{
    WH_OBJECT_ATTRIBUTES a, backup;
    long status;
    long unsupported = (long)0xC00000BBL;   /* STATUS_NOT_SUPPORTED */
    long notFound = (long)0xC0000034L;      /* STATUS_OBJECT_NAME_NOT_FOUND */
    const unsigned long copyVersions[] = { 0x0310UL, 0x0350UL, 0x0351UL, 0x0400UL };
    const unsigned long passVersions[] = { 0x0500UL, 0x0501UL };
    size_t i;

    memset(&a, 0xa5, sizeof(a));
    a.Attributes = 0x200UL | 0x1UL | 0x80000000UL;
    backup = a;

    /* NULL attributes forwarded as NULL, and called. */
    forwardCalls = 0; forwardPointer = &a; forwardStatus = 0;
    status = WhAttributesForward(forwardCall, NULL, NULL, 0x0400);
    CHECK(status == 0 && forwardCalls == 1 && forwardPointer == NULL);

    /* Below 5: the native routine sees a different pointer with 0x200 cleared
     * and the other fields and bits kept; the caller's block is unchanged. */
    for (i = 0; i < sizeof(copyVersions) / sizeof(copyVersions[0]); ++i) {
        forwardCalls = 0; forwardPointer = NULL; forwardStatus = 0;
        status = WhAttributesForward(forwardCall, NULL, &a, copyVersions[i]);
        CHECK(status == 0 && forwardCalls == 1);
        CHECK(forwardPointer != NULL && forwardPointer != (void *)&a);
        CHECK(forwardSaw.Attributes == (a.Attributes & ~0x200UL));
        CHECK(forwardSaw.Length == a.Length && forwardSaw.RootDirectory == a.RootDirectory &&
              forwardSaw.ObjectName == a.ObjectName && forwardSaw.SecurityDescriptor == a.SecurityDescriptor &&
              forwardSaw.SecurityQualityOfService == a.SecurityQualityOfService);
        CHECK(memcmp(&a, &backup, sizeof(a)) == 0);
    }

    /* 5 or later: the caller's own pointer is passed. */
    for (i = 0; i < sizeof(passVersions) / sizeof(passVersions[0]); ++i) {
        forwardCalls = 0; forwardPointer = NULL; forwardStatus = 0;
        status = WhAttributesForward(forwardCall, NULL, &a, passVersions[i]);
        CHECK(status == 0 && forwardCalls == 1);
        CHECK(forwardPointer == (void *)&a);
        CHECK(forwardSaw.Attributes == a.Attributes);
        CHECK(memcmp(&a, &backup, sizeof(a)) == 0);
    }

    /* A failure status comes back unchanged. */
    forwardCalls = 0; forwardStatus = notFound;
    status = WhAttributesForward(forwardCall, NULL, &a, 0x0400);
    CHECK(status == notFound && forwardCalls == 1);

    /* A NULL call: STATUS_NOT_SUPPORTED, nothing called. */
    forwardCalls = 0; forwardPointer = &a;
    status = WhAttributesForward(NULL, NULL, &a, 0x0400);
    CHECK(status == unsupported && forwardCalls == 0 && forwardPointer == &a);
}

static void affinitySlotReuse(void)
{
    const void *slots[32] = { 0 };
    char threads[33];
    unsigned i, reaped = 0;
    int tracked = 0, available = 0;
    for (i = 0; i < 32; ++i) {
        CHECK(WhAffinitySlot(slots[i], &threads[i], 0) == WH_AFFINITY_FREE);
        slots[i] = &threads[i];
    }
    CHECK(WhAffinitySlot(slots[0], &threads[0], 0) == WH_AFFINITY_CURRENT);
    CHECK(WhAffinitySlot(slots[1], &threads[0], 0) == WH_AFFINITY_OCCUPIED);
    for (i = 0; i < 32; ++i) {
        int slot = WhAffinitySlot(slots[i], &threads[32], 0);
        tracked |= slot == WH_AFFINITY_CURRENT;
        available |= slot == WH_AFFINITY_FREE || slot == WH_AFFINITY_REAP;
    }
    CHECK(!tracked && !available);

    /* All 32 threads exit without restoring. The next bind must have room
     * and hand back each of the dead threads' references. */
    for (i = 0; i < 32; ++i) {
        if (WhAffinitySlot(slots[i], &threads[32], 1) == WH_AFFINITY_REAP) {
            ++reaped;
            slots[i] = NULL;
        }
    }
    CHECK(reaped == 32);
    CHECK(WhAffinitySlot(slots[0], &threads[32], 0) == WH_AFFINITY_FREE);
}

static unsigned long actualMask, rejectedMask;
static unsigned applies;

static void resetAffinity(WH_AFFINITY_STATE *state)
{
    memset(state, 0, sizeof(*state));
    actualMask = 1;
    rejectedMask = 0;
    applies = 0;
}

static int applyAffinity(void *context, unsigned long mask, unsigned long *previous)
{
    (void)context;
    ++applies;
    if (mask == rejectedMask) return 0;
    if (previous) *previous = actualMask;
    actualMask = mask;
    return 1;
}

static int applyNative(void *context, unsigned long mask, unsigned long *previous)
{
    (void)previous;
    (void)context;
    ++applies;
    actualMask = mask ? mask : 1;
    return 1;
}

static void affinityRestore(void)
{
    WH_AFFINITY_STATE state;
    unsigned long saved;

    resetAffinity(&state);
    rejectedMask = 2;
    CHECK(WhAffinitySet(&state, 1, 2, 1, 0, applyAffinity, NULL) == 0);
    CHECK(!state.Applied && !state.Original && !state.Current && applies == 1);
    CHECK(WhAffinityRevert(&state, 0, applyAffinity, NULL));
    CHECK(actualMask == 1 && applies == 1);

    resetAffinity(&state);
    CHECK(WhAffinitySet(&state, 1, 2, 1, 0, applyAffinity, NULL) == 0);
    CHECK(state.Applied && state.Original == 1 && state.Current == 2);
    CHECK(WhAffinityRevert(&state, 0, applyAffinity, NULL));
    CHECK(actualMask == 1 && applies == 2);

    resetAffinity(&state);
    CHECK(WhAffinitySet(&state, 1, 2, 1, 0, applyAffinity, NULL) == 0);
    CHECK(WhAffinitySet(&state, 0, 4, 0, 0, applyAffinity, NULL) == 2 && applies == 1);
    saved = WhAffinitySet(&state, 0, 3, 1, 0, applyAffinity, NULL);
    CHECK(saved == 2 && actualMask == 3);
    CHECK(!WhAffinityRevert(&state, saved, applyAffinity, NULL));
    CHECK(actualMask == 2 && state.Current == 2);
    CHECK(WhAffinityRevert(&state, 0, applyAffinity, NULL));
    CHECK(actualMask == 1 && applies == 4);

    resetAffinity(&state);
    rejectedMask = 2;
    CHECK(WhAffinitySet(&state, 1, 2, 1, 0, applyAffinity, NULL) == 0);
    saved = WhAffinitySet(&state, 0, 3, 1, 0, applyAffinity, NULL);
    CHECK(saved == 1 && state.Original == 1 && state.Applied);
    CHECK(!WhAffinityRevert(&state, saved, applyAffinity, NULL));
    CHECK(actualMask == 1 && applies == 3);
    CHECK(WhAffinityRevert(&state, 0, applyAffinity, NULL));
    CHECK(applies == 3);

    resetAffinity(&state);
    CHECK(WhAffinitySet(&state, 1, 2, 1, 0, applyAffinity, NULL) == 0);
    rejectedMask = 1;
    CHECK(!WhAffinityRevert(&state, 0, applyAffinity, NULL));
    CHECK(state.Applied && state.Original == 1 && state.Current == 2 && actualMask == 2);
    rejectedMask = 0;
    CHECK(WhAffinityRevert(&state, 0, applyAffinity, NULL));
    CHECK(actualMask == 1 && applies == 3 && !state.Stale);

    resetAffinity(&state);
    CHECK(WhAffinitySet(&state, 1, 2, 1, 0, applyAffinity, NULL) == 0);
    rejectedMask = 1;
    CHECK(!WhAffinityRevert(&state, 0, applyAffinity, NULL) && state.Stale);
    rejectedMask = 0;
    CHECK(WhAffinitySet(&state, 0, 3, 1, 0, applyAffinity, NULL) == 0);
    CHECK(!state.Stale && state.Applied && state.Original == 1 && state.Current == 3);
    CHECK(WhAffinityRevert(&state, 0, applyAffinity, NULL));
    CHECK(actualMask == 1 && applies == 4);

    resetAffinity(&state);
    CHECK(WhAffinitySet(&state, 1, 2, 1, 1, applyNative, NULL) == 0);
    CHECK(state.Applied && state.Native && !state.Original);
    saved = WhAffinitySet(&state, 0, 3, 1, 1, applyNative, NULL);
    CHECK(saved == 2 && actualMask == 3);
    CHECK(!WhAffinityRevert(&state, saved, applyNative, NULL) && actualMask == 2);
    CHECK(WhAffinityRevert(&state, 0, applyNative, NULL) && actualMask == 1);
    CHECK(!WhAffinityRevert(NULL, 0, applyNative, NULL) && applies == 4);
}

typedef struct {
    WH_AFFINITY_STATE State;
    int Reserved;
} AFFINITY_SLOT;

static int applyWithDpc(void *context, unsigned long mask, unsigned long *previous)
{
    AFFINITY_SLOT *slot = context;
    unsigned long saved;
    int applied = applyAffinity(NULL, mask, previous);
    CHECK(slot->State.Busy && !slot->State.Applied && actualMask == mask);
    saved = WhAffinitySet(&slot->State, 0, 4, 1, 0, applyAffinity, NULL);
    CHECK(saved == 0 && applies == 1);
    /* A balanced DPC revert must keep the slot even though the outer
     * call has not written Applied yet. */
    if (WhAffinityRevert(&slot->State, saved, applyAffinity, NULL)) slot->Reserved = 0;
    CHECK(slot->Reserved && slot->State.Busy && !slot->State.Applied &&
          !slot->State.Original && !slot->State.Current && !slot->State.Stale &&
          applies == 1 && actualMask == mask);
    return applied;
}

static void affinityInterrupted(void)
{
    AFFINITY_SLOT slot;
    resetAffinity(&slot.State);
    slot.Reserved = 1;
    CHECK(WhAffinitySet(&slot.State, 1, 2, 1, 0, applyWithDpc, &slot) == 0);
    CHECK(slot.Reserved && !slot.State.Busy && slot.State.Applied &&
          slot.State.Original == 1 && slot.State.Current == 2);
    if (WhAffinityRevert(&slot.State, 0, applyAffinity, NULL)) slot.Reserved = 0;
    CHECK(!slot.Reserved && actualMask == 1 && applies == 2);
}

int main(void)
{
    affinitySlotReuse();
    affinityRestore();
    affinityInterrupted();
    maskCut();
    nativeMask();
    arrival();
    attributesCopy();
    attributesForward();
    if (failures) { printf("%d of %d checks failed\n", failures, checks); return 1; }
    printf("PASS: %d checks of the host's affinity pure pieces: masks, arrival, set and revert, and attributes.\n", checks);
    return 0;
}
