/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <stdlib.h>
#include "vxd_plat31.h"
#include "wkcc.h"

PVOID NTAPI WkVxdAllocatePriorityPool(POOL_TYPE, SIZE_T, ULONG, ULONG);
BOOLEAN WkVxdFreePriorityPool(PVOID, ULONG, BOOLEAN);
BOOLEAN WkVxdPriorityPoolContains(ULONG_PTR);

static const ULONG reservation = 0xc1200000UL;
static int failures, blocks, depth, reserved, failReserve, failCommit, failPool, raised;
static ULONG committed, lockable = 128, kind = WK_PLATFORM_95;
static int exceptionActive;
volatile KIRQL WkIrql;
#define CHECK(c) do { if (!(c)) { printf("FAIL %d: %s\n", __LINE__, #c); ++failures; } } while (0)

ULONG WkPlatKind(void) { return kind; }
ULONG WkPlatDisable(void) { return (ULONG)++depth; }
VOID WkPlatRestore(ULONG token) { CHECK(token == (ULONG)depth); --depth; }
VOID WkPlatDebug(PCSTR message) { CHECK(message != NULL); }

PVOID WkPoolAllocate(SIZE_T bytes)
{
    PVOID block;
    if (failPool) return NULL;
    block = malloc(bytes);
    if (block) ++blocks;
    return block;
}

VOID WkPoolFree(PVOID block) { free(block); --blocks; }

/* The held mutexes in a block go before its pages do. */
static ULONG_PTR forgotten;
static SIZE_T forgottenBytes;
VOID WkSchedForgetMutants(PVOID start, SIZE_T bytes)
{
    CHECK(depth);
    forgotten = (ULONG_PTR)start;
    forgottenBytes = bytes;
}

PVOID WkPlatReserve(ULONG pages)
{
    CHECK(!depth && pages == 2 && !reserved);
    if (failReserve) return NULL;
    reserved = 1;
    return (PVOID)(ULONG_PTR)reservation;
}

VOID WkPlatRelease(PVOID base)
{
    CHECK(!depth && reserved && (ULONG_PTR)base == reservation);
    if (committed) CHECK(forgotten / PAGE_SIZE == committed && forgottenBytes && forgottenBytes <= PAGE_SIZE);
    forgotten = 0;
    committed = 0;
    reserved = 0;
}

ULONG WK_CDECL WkVmmPageCommit(ULONG page, ULONG pages, ULONG pager, ULONG data, ULONG flags)
{
    CHECK(reserved && !committed && !depth);
    CHECK((page == reservation / PAGE_SIZE || page == reservation / PAGE_SIZE + 1) &&
          pages == 1 && pager == 3 && !data && flags == 0x20008UL);
    if (failCommit) return 0;
    committed = page;
    return 1;
}

ULONGLONG WK_CDECL WkVmmFreePageCounts(ULONG flags)
{
    CHECK(!flags);
    return ((ULONGLONG)lockable << 32) | 123;
}
int WkSehActive(void) { return exceptionActive; }
VOID NTAPI WkExRaiseStatus(unsigned long status)
{
    CHECK((NTSTATUS)status == STATUS_INSUFFICIENT_RESOURCES && exceptionActive && !depth);
    ++raised;
}

static void checkOrdinary(PVOID address)
{
    CHECK(address && !reserved && !committed && blocks == 1);
    if (address) CHECK(WkVxdFreePriorityPool(address, 0, FALSE));
    CHECK(!blocks);
}

int main(void)
{
    PVOID address;
    ULONG tag = 0x504f4f4cUL;

    address = WkVxdAllocatePriorityPool(NonPagedPool, 40, tag, 8);
    CHECK((ULONG_PTR)address == reservation + PAGE_SIZE - 40);
    CHECK(committed == reservation / PAGE_SIZE && blocks == 1);
    CHECK(WkVxdPriorityPoolContains((ULONG_PTR)address));
    CHECK(!WkVxdPriorityPoolContains(reservation + PAGE_SIZE));
    CHECK(WkVxdFreePriorityPool(address, tag + 1, TRUE) && reserved);
    CHECK(WkVxdFreePriorityPool(address, tag, TRUE) && !reserved && !blocks);
    CHECK(!WkVxdFreePriorityPool(address, tag, TRUE));

    address = WkVxdAllocatePriorityPool(NonPagedPool, 7, tag, 25);
    CHECK((ULONG_PTR)address == reservation + PAGE_SIZE);
    CHECK(committed == reservation / PAGE_SIZE + 1);
    CHECK(WkVxdFreePriorityPool(address, 0, FALSE) && !reserved && !blocks);

    failCommit = 1;
    checkOrdinary(WkVxdAllocatePriorityPool(NonPagedPool, 32, tag, 40));
    failCommit = 0;
    failReserve = 1;
    checkOrdinary(WkVxdAllocatePriorityPool(NonPagedPool, 32, tag, 40));
    failReserve = 0;
    WkIrql = DISPATCH_LEVEL;
    checkOrdinary(WkVxdAllocatePriorityPool(NonPagedPool, 32, tag, 40));
    CHECK(!WkVxdAllocatePriorityPool(PagedPool, 32, tag, 40));
    WkIrql = PASSIVE_LEVEL;
    kind = WK_PLATFORM_3X;
    checkOrdinary(WkVxdAllocatePriorityPool(NonPagedPool, 32, tag, 40));
    kind = WK_PLATFORM_95;
    checkOrdinary(WkVxdAllocatePriorityPool(NonPagedPool, PAGE_SIZE + 1, tag, 40));

    lockable = 16;
    CHECK(!WkVxdAllocatePriorityPool(NonPagedPool, 32, tag, 8));
    lockable = 4;
    CHECK(!WkVxdAllocatePriorityPool(NonPagedPool, 32, tag, 24));
    lockable = 0;
    checkOrdinary(WkVxdAllocatePriorityPool(NonPagedPool, 32, tag, 32));
    failPool = 1;
    CHECK(!WkVxdAllocatePriorityPool((POOL_TYPE)16, 32, tag, 40) && !raised);
    exceptionActive = 1;
    CHECK(!WkVxdAllocatePriorityPool((POOL_TYPE)16, 32, tag, 40) && raised == 1);
    CHECK(!blocks && !reserved && !depth);
    printf("wdxppool_test: guards, watermarks, tags and failure paths, %d failures\n", failures);
    return failures != 0;
}
