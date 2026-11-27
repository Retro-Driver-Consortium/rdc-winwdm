/* Host test of the pure pieces of the affinity work (design
 * record 0045): the arrival loop, the mask cut and the
 * attributes copy and forward (src/host/haffinity.h).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <string.h>
#include "../host/haffinity.h"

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

int main(void)
{
    maskCut();
    arrival();
    attributesCopy();
    attributesForward();
    if (failures) { printf("%d of %d checks failed\n", failures, checks); return 1; }
    printf("PASS: %d checks of the host's affinity pure pieces: the mask cut, the arrival loop, the attributes copy and forward.\n", checks);
    return 0;
}
