/* Host test of the pure pieces of the affinity and host's-word work (design
 * record 0045): the arrival loop, the mask cut, the word's rule and the
 * attributes copy (src/host/haffinity.h).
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

static void wordRule(void)
{
    WH_VOUCH_INPUTS in;
    memset(&in, 0, sizeof(in));
    in.NtVersion = 0x0400;
    in.CountKnown = 1;
    in.Count = 2;
    in.ZwSetInfoFound = 1;
    in.KeDelayFound = 1;
    in.PsCreateFound = 1;
    in.ProcessNamesFound = 1;
    in.LibraryNamesFound = 1;
    in.CallerIsSystem = 1;
    CHECK(WhVouchWord(&in) == 1 && WhVouchPoints14(&in) == 1);
    /* Point 5 alone: not in the System process. */
    in.CallerIsSystem = 0;
    CHECK(WhVouchWord(&in) == 0 && WhVouchPoints14(&in) == 1);
    in.CallerIsSystem = 1;
    /* Point 1: the version. */
    in.NtVersion = 0x0500;
    CHECK(!WhVouchPoints14(&in));
    in.NtVersion = 0x0300;
    CHECK(!WhVouchPoints14(&in));
    in.NtVersion = 0x0310;
    CHECK(WhVouchPoints14(&in));
    in.NtVersion = 0x0400;
    /* Point 2: a count not known (absent or 0) gives no word. */
    in.CountKnown = 0; in.Count = 0;
    CHECK(!WhVouchPoints14(&in));
    in.CountKnown = 0; in.Count = 2;
    CHECK(!WhVouchPoints14(&in));
    /* Point 2: one processor needs no service; two need it. */
    in.CountKnown = 1; in.Count = 1; in.ZwSetInfoFound = 0; in.KeDelayFound = 0;
    CHECK(WhVouchPoints14(&in));
    in.Count = 2;
    CHECK(!WhVouchPoints14(&in));
    /* Point 3: two processors need the delay too. */
    in.ZwSetInfoFound = 1; in.KeDelayFound = 0;
    CHECK(!WhVouchPoints14(&in));
    in.KeDelayFound = 1;
    /* Point 3: PsCreateSystemThread, or the process names, missing. */
    in.PsCreateFound = 0;
    CHECK(!WhVouchPoints14(&in));
    in.PsCreateFound = 1; in.ProcessNamesFound = 0;
    CHECK(!WhVouchPoints14(&in));
    /* Point 4: a library name missing. */
    in.ProcessNamesFound = 1; in.LibraryNamesFound = 0;
    CHECK(!WhVouchPoints14(&in));
    in.LibraryNamesFound = 1;
    CHECK(WhVouchPoints14(&in));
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

int main(void)
{
    maskCut();
    arrival();
    wordRule();
    attributesCopy();
    if (failures) { printf("%d of %d checks failed\n", failures, checks); return 1; }
    printf("PASS: %d checks of the host's affinity and word pure pieces: the mask cut, the arrival loop, the word's rule, the attributes copy.\n", checks);
    return 0;
}
